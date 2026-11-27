#include <stdarg.h>
#include <string.h>

#include "harness.h"
#include "mcp2515.h"

static mcp2515_t chip;

/* What the tx callback saw. */
static struct {
    unsigned count;
    uint32_t id;
    bool     ext;
    uint8_t  dlc;
    uint8_t  data[8];
} sent;

static void on_tx(void *ctx, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data)
{
    (void)ctx;
    sent.count++;
    sent.id  = id;
    sent.ext = ext;
    sent.dlc = dlc;
    memcpy(sent.data, data, dlc);
}

static void fresh(void)
{
    memset(&sent, 0, sizeof(sent));
    mcp2515_init(&chip, on_tx, NULL);
}

/* One chip-select cycle: n bytes out, the answers into `in` (may be NULL). */
static void xfer(uint8_t *in, unsigned n, ...)
{
    va_list ap;

    va_start(ap, n);
    mcp2515_select(&chip, true);
    for (unsigned i = 0u; i < n; i++) {
        const uint8_t miso = mcp2515_spi(&chip, (uint8_t)va_arg(ap, int));
        if (in != NULL) {
            in[i] = miso;
        }
    }
    mcp2515_select(&chip, false);
    va_end(ap);
}

static uint8_t read_reg(uint8_t addr)
{
    uint8_t in[3];
    xfer(in, 3u, MCP_INSTR_READ, addr, 0x00);
    return in[2];
}

static uint8_t read_status(void)
{
    uint8_t in[2];
    xfer(in, 2u, MCP_INSTR_READ_STATUS, 0x00);
    return in[1];
}

/* The cell sensor node's start-up and its first CSN_CellTemps (0x120), byte for
 * byte as node/csn/mcp.c and main.c in btms-ecu send them. */
static void test_node_init_sequence_sends_the_frame(void)
{
    uint8_t in[3];

    fresh();
    xfer(NULL, 1u, MCP_INSTR_RESET);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CNF1, 0x00);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CNF2, 0x90);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CNF3, 0x02);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANINTE, 0x00);
    xfer(NULL, 4u, MCP_INSTR_BIT_MODIFY, MCP_CANCTRL, 0xE0, 0x00); /* REQOP normal */
    xfer(in, 3u, MCP_INSTR_READ, MCP_CANSTAT, 0x00);
    CHECK_EQ(in[2] >> 5, MCP_MODE_NORMAL);
    CHECK_EQ(chip.reg[MCP_CNF2], 0x90u);
    CHECK_EQ(chip.reg[MCP_CNF3], 0x02u);

    CHECK_EQ(read_status() & 0x04u, 0u); /* TXB0REQ clear: free to load */
    xfer(NULL, 14u, 0x40, 0x24, 0x00, 0x00, 0x00, 0x08,               /* 0x120 << 5 */
         0x82, 0x83, 0x84, 0x85, 0x00, 0x00, 0x07, 0x5C);
    CHECK_EQ(sent.count, 0u); /* loaded, not requested */
    xfer(NULL, 1u, 0x81);

    CHECK_EQ(sent.count, 1u);
    CHECK_EQ(sent.id, 0x120u);
    CHECK(!sent.ext);
    CHECK_EQ(sent.dlc, 8u);
    CHECK_EQ(sent.data[0], 0x82u);
    CHECK_EQ(sent.data[6], 0x07u);
    CHECK_EQ(sent.data[7], 0x5Cu);
    CHECK_EQ(read_status(), 0x08u); /* TX0IF, TXB0REQ cleared */
    CHECK_EQ(chip.frames_sent, 1u);
}

static void test_reset_state(void)
{
    fresh();
    chip.reg[MCP_CANINTE] = 0xFFu;
    xfer(NULL, 1u, MCP_INSTR_RESET);
    CHECK_EQ(read_reg(MCP_CANSTAT), 0x80u);
    CHECK_EQ(read_reg(MCP_CANCTRL), 0x87u);
    CHECK_EQ(read_reg(MCP_CANINTE), 0x00u);
    CHECK_EQ(mcp2515_mode(&chip), MCP_MODE_CONFIG);
}

static void test_canstat_and_canctrl_at_every_xe_xf(void)
{
    fresh();
    CHECK_EQ(read_reg(0x3Eu), 0x80u);
    CHECK_EQ(read_reg(0x7Fu), 0x87u);
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x5F, 0x60); /* CANCTRL via 0x5F: listen-only */
    CHECK_EQ(mcp2515_mode(&chip), MCP_MODE_LISTEN);
}

static void test_read_auto_increments(void)
{
    uint8_t in[5];

    fresh();
    xfer(NULL, 5u, MCP_INSTR_WRITE, 0x36, 0x11, 0x22, 0x33);
    xfer(in, 5u, MCP_INSTR_READ, 0x36, 0x00, 0x00, 0x00);
    CHECK_EQ(in[2], 0x11u);
    CHECK_EQ(in[3], 0x22u);
    CHECK_EQ(in[4], 0x33u);
}

static void test_bit_modify(void)
{
    fresh();
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANINTE, 0xA5);
    xfer(NULL, 4u, MCP_INSTR_BIT_MODIFY, MCP_CANINTE, 0x0F, 0x0A);
    CHECK_EQ(read_reg(MCP_CANINTE), 0xAAu); /* high nibble kept, low replaced */
    xfer(NULL, 4u, MCP_INSTR_BIT_MODIFY, MCP_CANINTE, 0x00, 0xFF); /* empty mask */
    CHECK_EQ(read_reg(MCP_CANINTE), 0xAAu);
}

static void test_cnf_writes_ignored_in_normal_mode(void)
{
    fresh();
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CNF1, 0x03);
    CHECK_EQ(read_reg(MCP_CNF1), 0x03u);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00); /* normal */
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CNF1, 0x07);
    xfer(NULL, 4u, MCP_INSTR_BIT_MODIFY, MCP_CNF2, 0xFF, 0xFF);
    CHECK_EQ(read_reg(MCP_CNF1), 0x03u);
    CHECK_EQ(read_reg(MCP_CNF2), 0x00u);
}

static void test_read_status_bits(void)
{
    fresh();
    /* Config mode: a request waits, so TXREQ stays visible. */
    xfer(NULL, 1u, 0x87); /* RTS for all three */
    CHECK_EQ(read_status(), 0x54u); /* TXB0REQ, TXB1REQ, TXB2REQ */
    CHECK_EQ(sent.count, 0u);

    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00); /* normal: all three leave */
    CHECK_EQ(sent.count, 3u);
    CHECK_EQ(read_status(), 0xA8u); /* TX0IF, TX1IF, TX2IF */

    CHECK(mcp2515_receive(&chip, 0x300u, false, 0u, NULL));
    CHECK_EQ(read_status(), 0xA9u); /* + RX0IF */
    CHECK(mcp2515_receive(&chip, 0x301u, false, 0u, NULL));
    CHECK_EQ(read_status(), 0xABu); /* + RX1IF */
}

static void test_priority_when_several_wait(void)
{
    fresh();
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x31, 0x20); /* TXB0: 0x100 */
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x41, 0x40); /* TXB1: 0x200 */
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x50, 0x03); /* TXB2 priority 3 */
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x51, 0x60); /* TXB2: 0x300 */
    xfer(NULL, 1u, 0x83); /* TXB0 and TXB1, both priority 0 */
    xfer(NULL, 1u, 0x84);
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00);
    CHECK_EQ(sent.count, 3u);
    CHECK_EQ(sent.id, 0x100u); /* last out: priority 0, lower buffer number */
}

static void test_load_tx_variants_and_extended_ids(void)
{
    fresh();
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00);
    /* 0x44: TXB2 from SIDH. 0x18DAF110, extended. */
    xfer(NULL, 6u, 0x44, 0xC6, 0xCA, 0xF1, 0x10, 0x02);
    /* 0x45: TXB2 from D0 */
    xfer(NULL, 3u, 0x45, 0xDE, 0xAD);
    xfer(NULL, 1u, 0x84);
    CHECK_EQ(sent.count, 1u);
    CHECK(sent.ext);
    CHECK_EQ(sent.id, 0x18DAF110u);
    CHECK_EQ(sent.dlc, 2u);
    CHECK_EQ(sent.data[0], 0xDEu);
    CHECK_EQ(sent.data[1], 0xADu);
}

static void test_receive_buffers_and_overflow(void)
{
    const uint8_t a[2] = { 0x01u, 0x02u };
    const uint8_t b[3] = { 0x0Au, 0x0Bu, 0x0Cu };
    uint8_t       in[8];

    fresh();
    CHECK(!mcp2515_receive(&chip, 0x100u, false, 2u, a)); /* config mode: deaf */
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00);

    CHECK(mcp2515_receive(&chip, 0x100u, false, 2u, a));
    CHECK(mcp2515_receive(&chip, 0x18DAF110u, true, 3u, b));
    CHECK(!mcp2515_receive(&chip, 0x200u, false, 2u, a));
    CHECK_EQ(chip.frames_lost, 1u);
    CHECK((read_reg(MCP_EFLG) & MCP_RX1OVR) != 0u);
    CHECK((read_reg(MCP_CANINTF) & MCP_ERRIF) != 0u);

    /* READ RX BUFFER 0x90: RXB0 from SIDH, and RX0IF clears when CS rises. */
    xfer(in, 8u, 0x90, 0, 0, 0, 0, 0, 0, 0);
    CHECK_EQ(in[1], 0x20u); /* SIDH of 0x100 */
    CHECK_EQ(in[2], 0x00u);
    CHECK_EQ(in[5], 2u);    /* DLC */
    CHECK_EQ(in[6], 0x01u);
    CHECK_EQ(in[7], 0x02u);
    CHECK_EQ(read_reg(MCP_CANINTF) & 0x03u, MCP_RX1IF);

    /* 0x96: RXB1 from D0 */
    xfer(in, 4u, 0x96, 0, 0, 0);
    CHECK_EQ(in[1], 0x0Au);
    CHECK_EQ(in[3], 0x0Cu);
    CHECK_EQ(read_reg(MCP_CANINTF) & 0x03u, 0u);
    CHECK_EQ(read_reg(0x72u) & MCP_SIDL_IDE, MCP_SIDL_IDE); /* RXB1SIDL: extended */

    /* The receive buffers can't be written over SPI. */
    xfer(NULL, 3u, MCP_INSTR_WRITE, 0x66, 0x55);
    CHECK_EQ(read_reg(0x66u), 0x01u);
}

static void test_int_line_follows_enabled_flags(void)
{
    fresh();
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANCTRL, 0x00);
    CHECK(mcp2515_receive(&chip, 0x100u, false, 0u, NULL));
    CHECK(!mcp2515_int_low(&chip)); /* flagged, not enabled */
    xfer(NULL, 3u, MCP_INSTR_WRITE, MCP_CANINTE, MCP_RX0IF);
    CHECK(mcp2515_int_low(&chip));
    xfer(NULL, 4u, MCP_INSTR_BIT_MODIFY, MCP_CANINTF, MCP_RX0IF, 0x00);
    CHECK(!mcp2515_int_low(&chip));
}

static void test_ignores_bytes_while_deselected_and_bad_instructions(void)
{
    fresh();
    CHECK_EQ(mcp2515_spi(&chip, MCP_INSTR_RESET), 0xFFu);
    xfer(NULL, 3u, 0x77, 0x2B, 0xFF); /* not an instruction */
    CHECK_EQ(chip.bad_instructions, 1u);
    CHECK_EQ(read_reg(MCP_CANINTE), 0x00u);
}

int main(void)
{
    test_node_init_sequence_sends_the_frame();
    test_reset_state();
    test_canstat_and_canctrl_at_every_xe_xf();
    test_read_auto_increments();
    test_bit_modify();
    test_cnf_writes_ignored_in_normal_mode();
    test_read_status_bits();
    test_priority_when_several_wait();
    test_load_tx_variants_and_extended_ids();
    test_receive_buffers_and_overflow();
    test_int_line_follows_enabled_flags();
    test_ignores_bytes_while_deselected_and_bad_instructions();
    TEST_MAIN_END();
}
