/*
 * MCP2515 stand-alone CAN controller, as seen from its SPI port (Microchip
 * DS20001801J). A device for the host side of an emulated board, not part of
 * the CPU core: it knows nothing about avr_t. The host wires it up:
 *
 *   avr_spi_on_transfer  -> mcp2515_spi        one byte each way
 *   chip select (a GPIO) -> mcp2515_select     every edge of the CS pin
 *   mcp2515_int_low      -> an input pin       the INT line, active low
 *   bus frames           -> mcp2515_receive    and the tx callback for the
 *                                              other direction
 *
 * What it models: the SPI instructions (RESET, READ, WRITE, BIT MODIFY, LOAD
 * TX BUFFER, REQUEST TO SEND, READ STATUS, READ RX BUFFER), the register file
 * with CANSTAT/CANCTRL reachable at every xE/xF address, the operation modes
 * (a REQOP write takes effect at once), CNF1-3 writable only in configuration
 * mode, three transmit buffers and two receive buffers with their interrupt
 * flags, and the INT line.
 *
 * What it doesn't: bit timing (a frame leaves the moment TXREQ is set in
 * normal mode), acceptance filters and masks (every frame is accepted),
 * rollover from RXB0 to RXB1 by BUKT (a frame goes to RXB0 if it is free,
 * else RXB1, else it is lost and RX1OVR is set), remote frames, one-shot
 * mode, error counters and bus-off, loopback, sleep and wake-up, RX STATUS,
 * and the RXnBF/TXnRTS pins. BIT MODIFY works on every register, where the
 * real chip limits it to some and treats the rest as a WRITE.
 */
#ifndef AVRCORE_DEVICES_MCP2515_H
#define AVRCORE_DEVICES_MCP2515_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Register addresses (Table 11-1, 11-2). */
#define MCP_BFPCTRL   0x0Cu
#define MCP_TXRTSCTRL 0x0Du
#define MCP_CANSTAT   0x0Eu
#define MCP_CANCTRL   0x0Fu
#define MCP_TEC       0x1Cu
#define MCP_REC       0x1Du
#define MCP_CNF3      0x28u
#define MCP_CNF2      0x29u
#define MCP_CNF1      0x2Au
#define MCP_CANINTE   0x2Bu
#define MCP_CANINTF   0x2Cu
#define MCP_EFLG      0x2Du
#define MCP_TXB0CTRL  0x30u   /* TXB1CTRL 0x40, TXB2CTRL 0x50 */
#define MCP_RXB0CTRL  0x60u   /* RXB1CTRL 0x70 */

/* Offsets inside a buffer, from its CTRL register. */
#define MCP_SIDH 1u
#define MCP_SIDL 2u
#define MCP_EID8 3u
#define MCP_EID0 4u
#define MCP_DLC  5u
#define MCP_D0   6u

/* CANINTF bits */
#define MCP_RX0IF 0x01u
#define MCP_RX1IF 0x02u
#define MCP_TX0IF 0x04u
#define MCP_TX1IF 0x08u
#define MCP_TX2IF 0x10u
#define MCP_ERRIF 0x20u

#define MCP_TXREQ  0x08u      /* in TXBnCTRL */
#define MCP_RX1OVR 0x80u      /* in EFLG */
#define MCP_SIDL_IDE 0x08u    /* extended identifier */

/* REQOP (CANCTRL 7:5) and OPMOD (CANSTAT 7:5) */
#define MCP_MODE_NORMAL   0u
#define MCP_MODE_SLEEP    1u
#define MCP_MODE_LOOPBACK 2u
#define MCP_MODE_LISTEN   3u
#define MCP_MODE_CONFIG   4u

/* SPI instructions (Table 12-1) */
#define MCP_INSTR_RESET       0xC0u
#define MCP_INSTR_READ        0x03u
#define MCP_INSTR_WRITE       0x02u
#define MCP_INSTR_BIT_MODIFY  0x05u
#define MCP_INSTR_LOAD_TX     0x40u   /* 0x40-0x45 */
#define MCP_INSTR_RTS         0x80u   /* 0x81-0x87 */
#define MCP_INSTR_READ_STATUS 0xA0u
#define MCP_INSTR_READ_RX     0x90u   /* 0x90, 0x92, 0x94, 0x96 */

/* A frame the controller puts on the bus. `data` holds `dlc` bytes. */
typedef void (*mcp_tx_fn)(void *ctx, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data);

typedef struct {
    uint8_t reg[128];

    mcp_tx_fn tx;
    void     *tx_ctx;

    /* The SPI conversation in progress. */
    bool    selected;
    uint8_t state;
    uint8_t instr;
    uint8_t addr;
    uint8_t mask;
    uint8_t clear_on_deselect;   /* RXnIF bits a READ RX BUFFER clears */

    /* Counters for the host. */
    uint32_t frames_sent;
    uint32_t frames_received;
    uint32_t frames_lost;        /* both receive buffers were full */
    uint32_t bad_instructions;
} mcp2515_t;

/* Power-on: the RESET instruction's state, configuration mode. */
void    mcp2515_init(mcp2515_t *m, mcp_tx_fn tx, void *ctx);
/* Every edge of chip select: true when it goes low (selected). */
void    mcp2515_select(mcp2515_t *m, bool cs_low);
/* One SPI byte while selected: returns what the chip drives on MISO. */
uint8_t mcp2515_spi(mcp2515_t *m, uint8_t mosi);
/* A frame from the bus. False if the controller isn't listening (not in
 * normal or listen-only mode) or both buffers were full. */
bool    mcp2515_receive(mcp2515_t *m, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data);
/* The INT pin is active: an enabled interrupt flag is set. */
bool    mcp2515_int_low(const mcp2515_t *m);

/* OPMOD, for a host that wants to show it. */
uint8_t mcp2515_mode(const mcp2515_t *m);

#ifdef __cplusplus
}
#endif

#endif /* AVRCORE_DEVICES_MCP2515_H */
