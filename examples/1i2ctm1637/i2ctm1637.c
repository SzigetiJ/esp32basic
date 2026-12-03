/*
 * Copyright 2024 SZIGETI János
 *
 * This file is part of Bilis ESP32 Basic, which is released under GNU General Public License.version 3.
 * See LICENSE or <https://www.gnu.org/licenses/> for full license details.
 */
#include <stdbool.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "clock.h"
#include "esp_attr.h"
#include "gpio.h"
#include "i2c.h"
#include "main.h"
#include "defines.h"
#include "romfunctions.h"
#include "iomux.h"
#include "dport.h"
#include "timg.h"
#include "typeaux.h"
#include "utils/uartutils.h"

// ============== Hard constants ==============
// #1: Timings
#define TM1637_I2C_FREQ_HZ     125000U
#define DISPLAY_UPDATE_PERIOD_MS  500U
#define UART_FREQ_HZ           115200U
// TM1637 requires somewhat greater T_SDAHOLD than 1/4 period.
// if the I2C clock period length is 32 APB clk cycles, T_SDAHOLD can be between 4 and 7 for TM1637
#define I2C_SDAHOLD                 5U

// #2: Channels / wires / addresses
#define I2C0_SCL_GPIO  22U
#define I2C0_SDA_GPIO  21U

#define TM1637_I2C_CH I2C0
#define I2C_INT_CH     23U

// #3 Sizes
#define TM1637_CELLS      4U
#define TM1637_COLON_POS  1U

#define CMD_SETDATA     0x40
#define CMD_SETADDRESS  0xC0
#define CMD_CTRLDISPLAY 0x80


// ============== Local types ==============

typedef struct {
  uint8_t au8SegDat[TM1637_CELLS];
  uint8_t u8Brightness;
  Isr fReadyCb;                         ///< Callback function to invoke when the whole transfer is complete.
  void *pvReadyCbArg;                   ///< Argument to pass to fReadyCb function.
} STm1637State;

typedef struct {
  STm1637State *psState;
  uint32_t u32tckStart;
} SReadyCbParam;

typedef struct {
  uint32_t u32tckStart; ///< Just for logging / debugging
  uint32_t u32tckCompl; ///< Also for logging / debugging
  uint8_t au8Bytes[3 + TM1637_CELLS];  ///< Bytes (command and data) to transfer
  uint8_t au8CmdIdx[4]; ///< Positions of command bytes in au8Bytes and the 'first after last' byte position.
  uint8_t u8CmdLen;     ///< Number of valid values in au8CmdIdx, without the 'first after last' value.
  uint8_t u8CmdCurr;    ///< Current command (index in au8CmdIdx).
  bool bReady;          ///< explicit communication ready indicator.
} SCommState;

// ============== Local function declarations ==============
// -------------- ISRs --------------
void _i2c_compl(void *pvParam);
void _i2c_error(void *pvParam);

// -------------- program logic --------------
static void _i2ctm1637_init();
static void _i2ctm1637_outer_cycle(uint64_t u64tckNow);
static void _i2ctm1637_inner_cycle();

// -------------- driver functions (should be moved to separate driver file)  --------------
static void _tm1637_flush_brightness(const STm1637State *psState, SCommState *psGroup);
static void _tm1637_flush_full(const STm1637State *psState, SCommState *psGroup);

void _write_bytes_i2c(const uint8_t *pu8Dat, uint8_t u8Len);

// =================== Global constants ================
const bool gbStartAppCpu = START_APP_CPU;
const uint16_t gu16Tim00Divisor = TIMG0T0_DIVISOR;
const uint64_t gu64tckSchedulePeriod = (TICKS_PER_SEC / SCHEDULE_FREQ_HZ);

// ==================== Local Data ================
static uint32_t gu32ErrorCnt = 0;
static SCommState gsCommState;
static STm1637State gsState;


static const TimerId gsTimer = {.eTimg = TIMG_0, .eTimer = TIMER0};
const uint8_t gau8NumToSeg[] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f, 0x77, 0x7c, 0x39, 0x5e, 0x79, 0x71};

// ============== Implementation ==============
// -------------- Internal functions --------------

static void _i2ctm1637_init() {
  gsCommState.bReady = true;
  gsState.u8Brightness = 0x08;
}

static void _i2ctm1637_outer_cycle(uint64_t u64tckNow) {
  static uint64_t u64tckNext = MS2TICKS(DISPLAY_UPDATE_PERIOD_MS);

  if (u64tckNext <= u64tckNow) {
    _i2ctm1637_inner_cycle();
    u64tckNext += MS2TICKS(DISPLAY_UPDATE_PERIOD_MS);
  }
}

static void _i2ctm1637_inner_cycle() {
  static uint8_t u8State = 0;
  static uint8_t u8DispCnt = 0;


  if (u8State == 0) {
    memset(gsState.au8SegDat, 0x40, TM1637_CELLS);
    _tm1637_flush_full(&gsState, &gsCommState);
  } else if (u8State == 1) {
    memset(gsState.au8SegDat, gau8NumToSeg[(u8DispCnt >> 1) & 0x0f] | ((u8DispCnt & 1) << 7), TM1637_CELLS);
    _tm1637_flush_full(&gsState, &gsCommState);
  } else if (u8State == 2) {
    gsState.u8Brightness = 10;
    _tm1637_flush_brightness(&gsState, &gsCommState);
  } else {
    gsState.u8Brightness = 8;
    _tm1637_flush_brightness(&gsState, &gsCommState);
  }

  uart_printf(&gsUART0, "state: %u - ", u8State);
  ++u8State;
  if (u8State == 4) {
    u8State = 0;
    ++u8DispCnt;
  }
}

static void _tm1637_flush_brightness(const STm1637State *psState, SCommState *psGroup) {
  if (!psGroup->bReady) {
    uart_printf(&gsUART0, "Comm channel not ready\r\n");
    return;
  }
  psGroup->au8CmdIdx[0] = 0;
  psGroup->au8CmdIdx[1] = 1;
  psGroup->au8Bytes[0] = CMD_CTRLDISPLAY | (psState->u8Brightness & 0x0f);
  psGroup->u8CmdCurr = 0;
  psGroup->u8CmdLen = 1;
  psGroup->bReady = false;

  _i2c_compl(psGroup);
}

static void _tm1637_flush_full(const STm1637State *psState, SCommState *psGroup) {
  // set segment data and brightness
  if (!psGroup->bReady) {
    uart_printf(&gsUART0, "Comm channel not ready\r\n");
    return;
  }
  psGroup->au8CmdIdx[0] = 0;
  psGroup->au8CmdIdx[1] = 1;
  psGroup->au8CmdIdx[2] = 2 + TM1637_CELLS;
  psGroup->au8CmdIdx[3] = 3 + TM1637_CELLS;
  psGroup->au8Bytes[0] = CMD_SETDATA;
  psGroup->au8Bytes[1] = CMD_SETADDRESS;
  for (int i = 0; i < TM1637_CELLS; ++i) {
    psGroup->au8Bytes[2 + i] = psState->au8SegDat[i];
  }
  psGroup->au8Bytes[6] = CMD_CTRLDISPLAY | (psState->u8Brightness & 0x0f);
  psGroup->u8CmdCurr = 0;
  psGroup->u8CmdLen = 3;
  psGroup->bReady = false;

  _i2c_compl(psGroup);
}

IRAM_ATTR void _write_bytes_i2c(const uint8_t *pu8Dat, uint8_t u8Len) {
  I2C_Type *psI2C = i2c_regs(TM1637_I2C_CH);
  RegAddr prData = i2c_nonfifo(TM1637_I2C_CH);

  i2c_reset_fifo(psI2C);

  // set data
  psI2C->COMD[0] = i2c_cmd_start();
  psI2C->COMD[1] = i2c_cmd_write(true, u8Len);
  psI2C->COMD[2] = i2c_cmd_stop();

  for (int i = 0; i < u8Len; ++i) {
    prData[i] = pu8Dat[i];
  }
}

IRAM_ATTR void _i2c_compl(void *pvParam) {
  SCommState *psParam = (SCommState*)pvParam;
  if (psParam->u8CmdCurr == psParam->u8CmdLen) {
    // ready
    psParam->u32tckCompl = timg_ticks(gsTimer);
    uart_printf(&gsUART0, "dt: %u ns\r\n", TICKS2NS(psParam->u32tckCompl - psParam->u32tckStart));
    psParam->bReady = true;
  } else {  // write next packet
    if (psParam->u8CmdCurr == 0) {
      psParam->u32tckStart = timg_ticks(gsTimer);
    }
    uint8_t u8PackLen = psParam->au8CmdIdx[psParam->u8CmdCurr + 1] - psParam->au8CmdIdx[psParam->u8CmdCurr];
    _write_bytes_i2c(psParam->au8Bytes + psParam->au8CmdIdx[psParam->u8CmdCurr], u8PackLen);
    ++psParam->u8CmdCurr;
    i2c_trans_start(i2c_regs(TM1637_I2C_CH));
  }
}

IRAM_ATTR void _i2c_error(void *pvParam) {
  ++gu32ErrorCnt;
  uart_printf(&gsUART0, "i2c error\r\n");
}



// -------------- Interface functions --------------

void prog_init_pro_pre() {
  // setup cpu clock
#if (CPU_CLK_SOURCE == 0)
  clock_switch_to_xtl(XTL_CLK_DIVISOR,  XTL_CLK_FREQ_MHZ / XTL_CLK_DIVISOR);
  clock_set_dig_vreg_dbias_wak(4);
#endif
  gsUART0.CLKDIV.raw = UART_HZ2CLKDIV(UART_FREQ_HZ, APB_FREQ_HZ);

  // setup i2c
  i2c_init_controller(TM1637_I2C_CH, I2C0_SCL_GPIO, I2C0_SDA_GPIO, HZ2APBTICKS(TM1637_I2C_FREQ_HZ));
  uint32_t rCtr = i2c_regs(TM1637_I2C_CH)->CTR;
  rCtr |= 1 << 6; // set reversed bit order
  i2c_regs(TM1637_I2C_CH)->CTR = rCtr;
  uint32_t rSdaHold = i2c_regs(TM1637_I2C_CH)->SDA_HOLD;
  rSdaHold += I2C_SDAHOLD;
  i2c_regs(TM1637_I2C_CH)->SDA_HOLD = rSdaHold;
  i2c_isr_init();

  i2c_isr_start(CPU_PRO, TM1637_I2C_CH, I2C_INT_CH);

  i2c_isr_register(TM1637_I2C_CH, I2C_INT_MASK_ERR, _i2c_error, NULL);
  i2c_isr_register(TM1637_I2C_CH, I2C_INT_TRANS_COMPL, _i2c_compl, &gsCommState);

  // initialize device / device state
  _i2ctm1637_init();
}

void prog_init_app() {
}

void prog_init_pro_post() {
}

void prog_cycle_app(uint64_t u64tckNow) {
}

void prog_cycle_pro(uint64_t u64tckNow) {
  _i2ctm1637_outer_cycle(u64tckNow);
}
