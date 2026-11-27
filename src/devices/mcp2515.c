#include "mcp2515.h"

#include <string.h>

/* What the next byte on the SPI means. */
enum {
    ST_IDLE = 0,    /* not selected, or the conversation is over */
    ST_INSTR,       /* the first byte after chip select falls */
    ST_ADDR,        /* READ, WRITE, BIT MODIFY: the address */
    ST_READ,        /* clocking registers out, auto-incrementing */
    ST_WRITE,       /* clocking registers in, auto-incrementing */
    ST_LOAD,        /* LOAD TX BUFFER: like WRITE, without the rules */
    ST_MASK,        /* BIT MODIFY: the mask */
    ST_BITS,        /* BIT MODIFY: the data */
    ST_STATUS       /* READ STATUS: the same byte for as long as you like */
};

#define REG_MASK 0x7Fu

static uint8_t opmod(const mcp2515_t *m)
{
    return (uint8_t)(m->reg[MCP_CANSTAT] >> 5);
}

static uint8_t tx_base(unsigned n)
{
    return (uint8_t)(MCP_TXB0CTRL + 0x10u * n);
}

/* CANSTAT and CANCTRL answer at every address ending in E and F (Table 11-1). */
static uint8_t canonical(uint8_t addr)
{
    addr = (uint8_t)(addr & REG_MASK);
    if ((addr & 0x0Fu) == 0x0Eu) {
        return MCP_CANSTAT;
    }
    if ((addr & 0x0Fu) == 0x0Fu) {
        return MCP_CANCTRL;
    }
    return addr;
}

static uint32_t decode_id(const uint8_t *b, bool *ext)
{
    const uint32_t sidh = b[MCP_SIDH];
    const uint32_t sidl = b[MCP_SIDL];

    *ext = (sidl & MCP_SIDL_IDE) != 0u;
    if (!*ext) {
        return (sidh << 3) | (sidl >> 5);
    }
    return (sidh << 21) | ((sidl >> 5) << 18) | ((sidl & 0x03u) << 16) |
           ((uint32_t)b[MCP_EID8] << 8) | b[MCP_EID0];
}

static void encode_id(uint8_t *b, uint32_t id, bool ext)
{
    if (ext) {
        b[MCP_SIDH] = (uint8_t)((id >> 21) & 0xFFu);
        b[MCP_SIDL] = (uint8_t)((((id >> 18) & 0x07u) << 5) | MCP_SIDL_IDE | ((id >> 16) & 0x03u));
        b[MCP_EID8] = (uint8_t)((id >> 8) & 0xFFu);
        b[MCP_EID0] = (uint8_t)(id & 0xFFu);
    } else {
        b[MCP_SIDH] = (uint8_t)((id >> 3) & 0xFFu);
        b[MCP_SIDL] = (uint8_t)((id & 0x07u) << 5);
        b[MCP_EID8] = 0u;
        b[MCP_EID0] = 0u;
    }
}

/* A buffer whose TXREQ is set leaves at once, but only in normal mode; in any
 * other mode it waits for the switch to normal. */
static void try_send(mcp2515_t *m, unsigned n)
{
    uint8_t *b = &m->reg[tx_base(n)];
    uint8_t  dlc;
    uint32_t id;
    bool     ext;

    if ((b[0] & MCP_TXREQ) == 0u || opmod(m) != MCP_MODE_NORMAL) {
        return;
    }
    id  = decode_id(b, &ext);
    dlc = (uint8_t)(b[MCP_DLC] & 0x0Fu);
    if (dlc > 8u) {
        dlc = 8u; /* 9-15 mean 8 on classic CAN */
    }
    if (m->tx != NULL) {
        m->tx(m->tx_ctx, id, ext, dlc, &b[MCP_D0]);
    }
    m->frames_sent++;
    b[0] = (uint8_t)(b[0] & (uint8_t)~MCP_TXREQ);
    m->reg[MCP_CANINTF] = (uint8_t)(m->reg[MCP_CANINTF] | (uint8_t)(MCP_TX0IF << n));
}

/* Highest TXP first, and the higher buffer number on a tie (3.2). Only matters
 * when several buffers are waiting for normal mode. */
static void send_pending(mcp2515_t *m)
{
    for (int prio = 3; prio >= 0; prio--) {
        for (int n = 2; n >= 0; n--) {
            if ((m->reg[tx_base((unsigned)n)] & 0x03u) == (unsigned)prio) {
                try_send(m, (unsigned)n);
            }
        }
    }
}

static void reset(mcp2515_t *m)
{
    memset(m->reg, 0, sizeof(m->reg));
    m->reg[MCP_CANSTAT] = (uint8_t)(MCP_MODE_CONFIG << 5);
    m->reg[MCP_CANCTRL] = 0x87u; /* REQOP config, CLKEN, CLKPRE /8 */
}

/* A write from the SPI side, with the rules of each register. */
static void write_reg(mcp2515_t *m, uint8_t addr, uint8_t value)
{
    addr = canonical(addr);

    switch (addr) {
    case MCP_CANSTAT:
    case MCP_TEC:
    case MCP_REC:
        return; /* read-only */

    case MCP_CANCTRL: {
        const uint8_t reqop = (uint8_t)(value >> 5);
        m->reg[MCP_CANCTRL] = value;
        if (reqop <= MCP_MODE_CONFIG) {
            m->reg[MCP_CANSTAT] = (uint8_t)((m->reg[MCP_CANSTAT] & 0x1Fu) | (uint8_t)(reqop << 5));
            send_pending(m);
        }
        return;
    }

    case MCP_CNF1:
    case MCP_CNF2:
    case MCP_CNF3:
        if (opmod(m) == MCP_MODE_CONFIG) {
            m->reg[addr] = value;
        }
        return;

    case MCP_EFLG:
        /* Only the two overflow bits can be written, and only cleared. */
        m->reg[MCP_EFLG] = (uint8_t)(m->reg[MCP_EFLG] & (value | 0x3Fu));
        return;

    default:
        break;
    }

    if (addr == tx_base(0) || addr == tx_base(1) || addr == tx_base(2)) {
        /* ABTF, MLOA and TXERR are the chip's; TXREQ and TXP are ours. */
        m->reg[addr] = (uint8_t)((m->reg[addr] & 0x70u) | (value & 0x0Bu));
        try_send(m, (unsigned)((addr - MCP_TXB0CTRL) >> 4));
        return;
    }
    if ((addr > MCP_RXB0CTRL && addr <= MCP_RXB0CTRL + 0x0Du) ||
        (addr > MCP_RXB0CTRL + 0x10u && addr <= MCP_RXB0CTRL + 0x1Du)) {
        return; /* receive buffers are read-only */
    }
    m->reg[addr] = value;
}

static uint8_t read_status(const mcp2515_t *m)
{
    const uint8_t intf = m->reg[MCP_CANINTF];
    uint8_t       s    = (uint8_t)(intf & (MCP_RX0IF | MCP_RX1IF));

    for (unsigned n = 0u; n < 3u; n++) {
        if ((m->reg[tx_base(n)] & MCP_TXREQ) != 0u) {
            s = (uint8_t)(s | (uint8_t)(0x04u << (2u * n)));
        }
        if ((intf & (uint8_t)(MCP_TX0IF << n)) != 0u) {
            s = (uint8_t)(s | (uint8_t)(0x08u << (2u * n)));
        }
    }
    return s;
}

static void start_instruction(mcp2515_t *m, uint8_t instr)
{
    m->instr = instr;
    m->state = ST_IDLE; /* whatever isn't recognised: ignore the rest */

    if (instr == MCP_INSTR_RESET) {
        reset(m);
    } else if (instr == MCP_INSTR_READ || instr == MCP_INSTR_WRITE ||
               instr == MCP_INSTR_BIT_MODIFY) {
        m->state = ST_ADDR;
    } else if ((instr & 0xF8u) == MCP_INSTR_LOAD_TX && (instr & 0x07u) <= 5u) {
        /* 0100 0abc: buffer ab, c = start at D0 instead of SIDH */
        const unsigned n = (instr >> 1) & 0x03u;
        m->addr  = (uint8_t)(tx_base(n) + (((instr & 0x01u) != 0u) ? MCP_D0 : MCP_SIDH));
        m->state = ST_LOAD;
    } else if ((instr & 0xF8u) == MCP_INSTR_RTS && (instr & 0x07u) != 0u) {
        for (unsigned n = 0u; n < 3u; n++) {
            if ((instr & (1u << n)) != 0u) {
                m->reg[tx_base(n)] = (uint8_t)(m->reg[tx_base(n)] | MCP_TXREQ);
                try_send(m, n);
            }
        }
    } else if (instr == MCP_INSTR_READ_STATUS) {
        m->state = ST_STATUS;
    } else if ((instr & 0xF9u) == MCP_INSTR_READ_RX) {
        /* 1001 0nm0: buffer n, m = start at D0 instead of SIDH */
        const unsigned n    = (instr >> 2) & 0x01u;
        const uint8_t  base = (uint8_t)(MCP_RXB0CTRL + 0x10u * n);
        m->addr  = (uint8_t)(base + (((instr & 0x02u) != 0u) ? MCP_D0 : MCP_SIDH));
        m->clear_on_deselect = (uint8_t)(MCP_RX0IF << n);
        m->state = ST_READ;
    } else {
        m->bad_instructions++;
    }
}

void mcp2515_init(mcp2515_t *m, mcp_tx_fn tx, void *ctx)
{
    memset(m, 0, sizeof(*m));
    m->tx     = tx;
    m->tx_ctx = ctx;
    reset(m);
}

void mcp2515_select(mcp2515_t *m, bool cs_low)
{
    if (cs_low == m->selected) {
        return; /* not an edge */
    }
    m->selected = cs_low;
    if (cs_low) {
        m->state             = ST_INSTR;
        m->clear_on_deselect = 0u;
        return;
    }
    // Chip select rising ends every instruction; READ RX BUFFER clears its
    // receive flag here, which is the point of using it (12.4).
    m->reg[MCP_CANINTF] = (uint8_t)(m->reg[MCP_CANINTF] & (uint8_t)~m->clear_on_deselect);
    m->clear_on_deselect = 0u;
    m->state             = ST_IDLE;
}

uint8_t mcp2515_spi(mcp2515_t *m, uint8_t mosi)
{
    uint8_t out = 0xFFu; /* MISO is high-impedance unless the chip is talking */

    if (!m->selected) {
        return out;
    }

    switch (m->state) {
    case ST_INSTR:
        start_instruction(m, mosi);
        break;
    case ST_ADDR:
        m->addr  = (uint8_t)(mosi & REG_MASK);
        m->state = (m->instr == MCP_INSTR_READ)  ? ST_READ
                 : (m->instr == MCP_INSTR_WRITE) ? ST_WRITE
                                                 : ST_MASK;
        break;
    case ST_READ:
        out     = m->reg[canonical(m->addr)];
        m->addr = (uint8_t)((m->addr + 1u) & REG_MASK);
        break;
    case ST_WRITE:
        write_reg(m, m->addr, mosi);
        m->addr = (uint8_t)((m->addr + 1u) & REG_MASK);
        break;
    case ST_LOAD:
        m->reg[m->addr] = mosi;
        m->addr = (uint8_t)((m->addr + 1u) & REG_MASK);
        break;
    case ST_MASK:
        m->mask  = mosi;
        m->state = ST_BITS;
        break;
    case ST_BITS: {
        const uint8_t addr = canonical(m->addr);
        write_reg(m, addr, (uint8_t)((m->reg[addr] & (uint8_t)~m->mask) | (mosi & m->mask)));
        m->state = ST_IDLE;
        break;
    }
    case ST_STATUS:
        out = read_status(m);
        break;
    default:
        break;
    }
    return out;
}

bool mcp2515_receive(mcp2515_t *m, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data)
{
    const uint8_t mode = opmod(m);
    unsigned      n;
    uint8_t      *b;

    if (mode != MCP_MODE_NORMAL && mode != MCP_MODE_LISTEN) {
        return false;
    }
    if ((m->reg[MCP_CANINTF] & MCP_RX0IF) == 0u) {
        n = 0u;
    } else if ((m->reg[MCP_CANINTF] & MCP_RX1IF) == 0u) {
        n = 1u;
    } else {
        m->reg[MCP_EFLG]    = (uint8_t)(m->reg[MCP_EFLG] | MCP_RX1OVR);
        m->reg[MCP_CANINTF] = (uint8_t)(m->reg[MCP_CANINTF] | MCP_ERRIF);
        m->frames_lost++;
        return false;
    }

    if (dlc > 8u) {
        dlc = 8u;
    }
    b = &m->reg[MCP_RXB0CTRL + 0x10u * n];
    encode_id(b, id, ext);
    b[MCP_DLC] = dlc;
    memset(&b[MCP_D0], 0, 8u);
    if (dlc > 0u && data != NULL) {
        memcpy(&b[MCP_D0], data, dlc);
    }
    m->reg[MCP_CANINTF] = (uint8_t)(m->reg[MCP_CANINTF] | (uint8_t)(MCP_RX0IF << n));
    m->frames_received++;
    return true;
}

bool mcp2515_int_low(const mcp2515_t *m)
{
    return (m->reg[MCP_CANINTF] & m->reg[MCP_CANINTE]) != 0u;
}

uint8_t mcp2515_mode(const mcp2515_t *m)
{
    return opmod(m);
}
