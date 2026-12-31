/*
  tef6686-nano-xdr - Unified Arduino Nano XDR-GTK reference firmware for NXP TEF6686.

  Consolidated from the hardware-verified F8602-plus baseline with selectable
  V102/V205 DSP patches, configurable crystal reference, optional I2S digital
  audio output, I2C diagnostics (E/e), adjustable status interval (I), and
  selectable G/Z protocol semantics (see config.h).

  Retained hardware-verified fixes:
  - Handshake accepts LF, CRLF, and CR; command parser ignores CR (macOS/Windows).
  - Explicit APPL_Set_OperationMode(0) after init so TEF6686 enters FM active state=3.
  - FM quality read uses 6 words and treats status 0xFFFA as invalid (outputs 0,0,0).
  - Bounds-checked FIR filter index lookup (safe when current_filter == -1 adaptive).
  - Bandwidth W/Sw commands use uint32_t Hz converted to 0.1 kHz TEF API units.
  - Interruptible spectrum scan (Sa/Sb/Sc/Sf/Sw/Sz/H/J/K) restores previous state.
  - Runtime 'x' command replies "OK".

  Based on upstream community work by Konrad Kosmatka (xdr-gtk / xdr-i2c),
  Eustake (marsel90), VoXiTPro, and PE5PVB.
  Modified & consolidated by wwek (single-source V102/V205 + config.h + fixes above).
  Tested target: Arduino Nano V3.0 (ATmega328P, 5V, old bootloader).
*/

#include <Wire.h>
#include <stdarg.h>

#include "config.h"
#include "tef_init_presets.h"

#if defined(TEF_PATCH_V102)
#include "tef_patch_v102.h"
#elif defined(TEF_PATCH_V205)
#include "tef_patch_v205.h"
#endif

#define SERIAL_BUFFER_SIZE 16
#define TEF_PATCH_CHUNK_BYTES 24U

static char buff[SERIAL_BUFFER_SIZE];
static uint8_t buff_pos = 0;

static uint32_t REG_FREQ = 0;
static uint32_t MODA_FREQ = 0;
static uint32_t MODF_FREQ = 0;
static uint32_t timer = 0;
static uint32_t timer_RDS = 0;
static uint16_t quality_interval_ms = TIMER_INTERVAL_DEFAULT;

static int8_t current_filter = -1; // -1 = adaptive filter
static int8_t forced_mono = 0;
static int16_t LevelOffset = 0;
static int16_t Level = 0;
static int16_t AudioLevel = 0;
static int16_t LevelA = 0;
static int8_t mode = 0;
static int8_t AGC_tress = 0;
#if TEF_G_CMD_MODE == TEF_G_CMD_MODE_IF_RF
static int8_t IFplus = 0;
static int8_t RFplus = 0;
#else
static int8_t CEQ_en = 1;
static int8_t IMS_en = 1;
#endif
static int8_t Squelch = 0;
static int16_t nDeemphasis = 0;
static int16_t volume = 0;
static uint32_t freq = 0;
static int8_t Filter_AM = 16;
static int8_t Filter_FM = 16;
static int8_t radio_mode = 0;
static int8_t scan_mode = 0;

/* Scan state */
static uint16_t scan_start = 0;
static uint16_t scan_end = 0;
static uint16_t scan_step = 0;
static uint8_t scan_filter = 0;
static uint16_t AM_start_scan = 0;
static uint16_t AM_scan_end = 0;
static uint16_t AM_scan_step = 0;
static uint32_t scan_bandwidth_hz = 0;
static bool autosquelch = false;
static bool dx_scan = false;
static uint8_t scan_hold = 5;

/* I2C diagnostics */
static const uint8_t DSP_I2C = TEF_I2C_ADDR;
static uint8_t last_i2c_write_error = 0;
static uint8_t last_i2c_read_len = 0;
static uint8_t last_i2c_read_expected = 0;

static uint8_t Write(const uint8_t *buf, uint8_t len)
{
  Wire.beginTransmission(DSP_I2C);
  for (uint8_t i = 0; i < len; i++)
    Wire.write(buf[i]);
  last_i2c_write_error = Wire.endTransmission();
  return last_i2c_write_error;
}

static uint8_t Read(uint8_t *buf, uint8_t len)
{
  uint8_t lenrec = Wire.requestFrom(DSP_I2C, len);
  last_i2c_read_len = lenrec;
  last_i2c_read_expected = len;
  for (uint8_t i = 0; i < lenrec; i++)
    buf[i] = Wire.read();
  return lenrec;
}

static void Set_Cmd(uint8_t mdl, uint8_t cmd, int len, ...)
{
  uint8_t buf[31];
  va_list vArgs;
  va_start(vArgs, len);
  buf[0] = mdl;
  buf[1] = cmd;
  buf[2] = 1;
  for (uint8_t i = 0; i < (uint8_t)len; i++)
  {
    uint16_t temp = (uint16_t)va_arg(vArgs, int);
    buf[3 + i * 2] = (uint8_t)(temp >> 8);
    buf[4 + i * 2] = (uint8_t)temp;
  }
  va_end(vArgs);
  Write(buf, (uint8_t)(len * 2 + 3));
}

static void Get_Cmd(uint8_t mdl, uint8_t cmd, int16_t *receive, int len)
{
  uint8_t buf[3];
  buf[0] = mdl;
  buf[1] = cmd;
  buf[2] = 1;
  Write(buf, 3);
  Read((uint8_t *)receive, (uint8_t)(2 * len));
  for (uint8_t i = 0; i < (uint8_t)len; i++)
  {
    uint16_t raw = (uint16_t)receive[i];
    uint16_t swapped = (uint16_t)((raw >> 8) | ((raw & 0xFFU) << 8));
    receive[i] = (int16_t)swapped;
  }
}

static bool is_filter_index_valid(int8_t filter)
{
  return filter >= 0 && filter <= 15;
}

static uint16_t get_fm_filter_value(int8_t filter)
{
  return is_filter_index_valid(filter) ? pgm_read_word_near(FMFilterMap + filter) : 1000;
}

static uint8_t get_am_filter_value(int8_t filter)
{
  return is_filter_index_valid(filter) ? pgm_read_byte_near(AMFilterMap + filter) : 30;
}

static uint16_t lookup_fm_bandwidth(uint32_t bandwidth_hz)
{
  // TEF6686 FM_Set_Bandwidth expects 0.1 kHz (100 Hz) units.
  uint32_t requested = bandwidth_hz / 100UL;
  uint32_t best_diff = 0xFFFFFFFFUL;
  uint16_t best = pgm_read_word_near(FMFilterMap);

  for (uint8_t i = 0; i < 16; i++)
  {
    uint16_t value = pgm_read_word_near(FMFilterMap + i);
    uint32_t diff = requested > value ? requested - value : value - requested;
    if (diff < best_diff)
    {
      best_diff = diff;
      best = value;
    }
  }

  return best;
}

static uint8_t lookup_am_bandwidth(uint32_t bandwidth_hz)
{
  // TEF6686 AM_Set_Bandwidth expects 0.1 kHz (100 Hz) units.
  uint32_t requested = bandwidth_hz / 100UL;
  uint32_t best_diff = 0xFFFFFFFFUL;
  uint8_t best = pgm_read_byte_near(AMFilterMap);

  for (uint8_t i = 0; i < 16; i++)
  {
    uint8_t value = pgm_read_byte_near(AMFilterMap + i);
    uint32_t diff = requested > value ? requested - value : value - requested;
    if (diff < best_diff)
    {
      best_diff = diff;
      best = value;
    }
  }

  return best;
}

static void set_fm_bandwidth_filter(int8_t filter)
{
  Set_Cmd(32, 10, 4, filter == -1 ? 1 : 0, get_fm_filter_value(filter), 1000, 1000);
}

static void set_am_bandwidth_filter(int8_t filter)
{
  Set_Cmd(33, 10, 2, 0, get_am_filter_value(filter));
}

static void set_bandwidth_hz(uint32_t bandwidth_hz)
{
  if (radio_mode == 0)
  {
    if (bandwidth_hz == 0)
      set_fm_bandwidth_filter(-1);
    else
      Set_Cmd(32, 10, 4, 0, lookup_fm_bandwidth(bandwidth_hz), 1000, 1000);
  }
  else
  {
    Set_Cmd(33, 10, 2, 0,
            bandwidth_hz == 0 ? get_am_filter_value(current_filter) : lookup_am_bandwidth(bandwidth_hz));
  }
}

static void dsp_write_data(const uint8_t *data)
{
  const uint8_t *pa = data;
  for (;;)
  {
    uint8_t len = pgm_read_byte_near(pa++);
    if (!len)
      break;
    uint8_t first = pgm_read_byte_near(pa);
    if (len == 2 && first == 0xFF)
    {
      uint8_t delaytime = pgm_read_byte_near(++pa);
      delay(delaytime);
      pa++;
    }
    else
    {
      Wire.beginTransmission(DSP_I2C);
      for (uint8_t i = 0; i < len; i++)
        Wire.write(pgm_read_byte_near(pa++));
      last_i2c_write_error = Wire.endTransmission();
    }
  }
}

static void dsp_write_patch_block(const uint8_t *progmem_data, uint16_t total_len)
{
  uint16_t offset = 0;
  while (offset < total_len)
  {
    uint16_t remaining = total_len - offset;
    uint8_t chunk = remaining > TEF_PATCH_CHUNK_BYTES ? TEF_PATCH_CHUNK_BYTES : (uint8_t)remaining;
    Wire.beginTransmission(DSP_I2C);
    Wire.write(0x1B);
    for (uint8_t i = 0; i < chunk; i++)
      Wire.write(pgm_read_byte_near(progmem_data + offset + i));
    last_i2c_write_error = Wire.endTransmission();
    offset += chunk;
  }
}

static uint8_t write_raw3(uint8_t b0, uint8_t b1, uint8_t b2)
{
  uint8_t buf[3] = {b0, b1, b2};
  return Write(buf, 3);
}

static void tef_boot_init(void)
{
  // Upload DSP patch and LUT payloads in 24-byte I2C chunks.
  write_raw3(0x1C, 0x00, 0x00); // Clear Required Initialization Control
  write_raw3(0x1C, 0x00, 0x74); // Set Required Initialization Control (1)
  dsp_write_patch_block(TEF_PATCH_DATA, (uint16_t)sizeof(TEF_PATCH_DATA));
  write_raw3(0x1C, 0x00, 0x00);
  write_raw3(0x1C, 0x00, 0x75); // Set Required Initialization Control (2)
  dsp_write_patch_block(TEF_LUT_DATA, (uint16_t)sizeof(TEF_LUT_DATA));
  write_raw3(0x1C, 0x00, 0x00);

  // Start firmware -> idle state, configure reference clock, then activate.
  write_raw3(0x14, 0x00, 0x01);
  delay(50);

  uint32_t xtal_hz = (uint32_t)TEF_XTAL_KHZ * 1000UL;
  Set_Cmd(64, 4, 3, (uint16_t)(xtal_hz >> 16), (uint16_t)(xtal_hz & 0xFFFFUL), (uint16_t)TEF_XTAL_TYPE);
  Set_Cmd(64, 5, 1, 1); // APPL_Activate -> active state (radio standby)
  delay(100);

  // Enable FM multipath suppression (iMS) and channel equalizer (cEQ),
  // then load the shared default FM/AM/DAC parameter set (INIT_SET1).
  Set_Cmd(32, 20, 1, 1);
  Set_Cmd(32, 22, 1, 1);
  dsp_write_data(INIT_SET1);
}

static void serial_hex(uint8_t val)
{
  Serial.print((val >> 4) & 0x0F, HEX);
  Serial.print(val & 0x0F, HEX);
}

static void scan(bool continuous)
{
  uint32_t scan_freq;

  if (scan_start < 6500)
  {
    scan_mode = 1;
    scan_start = AM_start_scan;
    scan_end = AM_scan_end;
    scan_step = AM_scan_step;
  }
  else
  {
    scan_mode = 0;
  }

  if (scan_mode == 0)
  {
    Set_Cmd(32, 1, 2, 1, scan_start);
  }
  else
  {
    set_am_bandwidth_filter((int8_t)scan_filter);
    Set_Cmd(33, 1, 2, 1, scan_start);
  }
  if (scan_bandwidth_hz > 0)
  {
    if (scan_mode == 0)
      Set_Cmd(32, 10, 4, 0, lookup_fm_bandwidth(scan_bandwidth_hz), 1000, 1000);
    else
      Set_Cmd(33, 10, 2, 0, lookup_am_bandwidth(scan_bandwidth_hz));
  }

  do
  {
    Serial.print('U');
    for (scan_freq = scan_start; scan_freq <= scan_end; scan_freq += scan_step)
    {
      if (Serial.available() > 0)
        break;
      Set_Cmd(scan_mode == 0 ? 32 : 33, 1, 2, 1, (uint16_t)scan_freq);
      Serial.print(scan_mode == 0 ? scan_freq * 10UL : scan_freq, DEC);
      Serial.print('=');
      delay(scan_hold == 0 ? 10 : (uint16_t)scan_hold * 10U);

      int16_t uQuality[4] = {0};
      Get_Cmd(scan_mode == 0 ? 32 : 33, 128, uQuality, 4);
      Serial.print(uQuality[1] / 10, DEC);
      Serial.print(',');
    }

    Serial.print('\n');
  } while (continuous && !Serial.available());

  if (radio_mode == 0)
  {
    set_fm_bandwidth_filter(current_filter);
    Set_Cmd(32, 1, 2, 1, (uint16_t)(REG_FREQ / 10UL));
  }
  else
  {
    set_am_bandwidth_filter(current_filter);
    Set_Cmd(33, 1, 2, 1, (uint16_t)REG_FREQ);
  }
}

static void get_RDS(void)
{
  int16_t uRDS_RDS[8] = {0};
  Get_Cmd(32, 131, uRDS_RDS, 8);
  if (bitRead(uRDS_RDS[0], 15) == 1)
  {
    Serial.print('P');
    serial_hex((uint8_t)((uint16_t)uRDS_RDS[1] >> 8));
    serial_hex((uint8_t)uRDS_RDS[1]);
    Serial.print('\n');
    Serial.print('R');
    serial_hex((uint8_t)((uint16_t)uRDS_RDS[2] >> 8));
    serial_hex((uint8_t)uRDS_RDS[2]);
    serial_hex((uint8_t)((uint16_t)uRDS_RDS[3] >> 8));
    serial_hex((uint8_t)uRDS_RDS[3]);
    serial_hex((uint8_t)((uint16_t)uRDS_RDS[4] >> 8));
    serial_hex((uint8_t)uRDS_RDS[4]);
    serial_hex((uint8_t)((uint16_t)uRDS_RDS[5] >> 8));
    Serial.print('\n');
  }
}

static void Set_AGC_tresshold(uint8_t val)
{
  if (val == 0)
  {
    Set_Cmd(32, 11, 2, 920, 0);
    Set_Cmd(33, 11, 1, 1020);
  }
  else if (val == 1)
  {
    Set_Cmd(32, 11, 2, 890, 0);
    Set_Cmd(33, 11, 1, 990);
  }
  else if (val == 2)
  {
    Set_Cmd(32, 11, 2, 870, 0);
    Set_Cmd(33, 11, 1, 970);
  }
  else
  {
    Set_Cmd(32, 11, 2, 840, 0);
    Set_Cmd(33, 11, 1, 940);
  }
}

#if TEF_G_CMD_MODE == TEF_G_CMD_MODE_IF_RF
static void Set_IF_RF(uint8_t val, uint8_t val1)
{
  if (val == 1 && val1 == 0)
  {
    Set_Cmd(32, 39, 1, 60);
    Set_Cmd(33, 39, 1, 60);
  }
  else if (val == 0 && val1 == 1)
  {
    Set_Cmd(32, 39, 1, 90);
    Set_Cmd(33, 39, 1, 60);
  }
  else if (val == 1 && val1 == 1)
  {
    Set_Cmd(32, 39, 1, 150);
    Set_Cmd(33, 39, 1, 120);
  }
  else
  {
    Set_Cmd(32, 39, 1, 0);
    Set_Cmd(33, 39, 1, 0);
  }
}
#else
static void Apply_CEQ_IMS(uint8_t eq, uint8_t ims)
{
  Set_Cmd(32, 0x14, 1, ims ? 1 : 0); // FM_Set_MphSuppression (iMS)
  Set_Cmd(32, 0x16, 1, eq ? 1 : 0);  // FM_Set_ChannelEqualizer (cEQ)
}
#endif

static void Set_Deempasis(uint8_t val)
{
  if (val == 0)
  {
    Set_Cmd(32, 31, 1, 500); // 50 us
    Set_Cmd(32, 85, 1, 0);
  }
  else if (val == 1)
  {
    Set_Cmd(32, 31, 1, 750); // 75 us
    Set_Cmd(32, 85, 1, 0);
  }
  else if (val == 2)
  {
    Set_Cmd(32, 31, 1, 0); // 0 us
    Set_Cmd(32, 85, 1, 0);
  }
  else if (val == 3)
  {
    Set_Cmd(32, 85, 1, 1); // MPX out mode (DAC_L: FM MPX, DAC_R: mono audio)
  }
}

void setup()
{
  Wire.begin();
  Wire.setWireTimeout(TEF_I2C_TIMEOUT_US, true);
  Serial.begin(SERIAL_PORT_SPEED);
  delay(40);

  int16_t uState = 0;
  Get_Cmd(64, 128, &uState, 1);
  if (uState < 2)
  {
    tef_boot_init();
  }
  else if (uState > 2)
  {
    Set_Cmd(64, 1, 1, 1);
  }
  // Explicitly enter FM active mode (state=3) so quality queries return valid data.
  Set_Cmd(64, 1, 1, 0);
  delay(50);

#if ENABLE_I2S_OUT
  // Enable I2S digital audio output on IIS_SD_1 (TEF6686 master, 16-bit I2S, 48 kHz).
  Set_Cmd(48, 22, 5, 33, 2, 16, 256, 4800);
  Set_Cmd(48, 13, 2, 33, 224);
#endif

  // Handshake accepts x\n, x\r\n, and x\r for Linux/macOS/Windows clients.
  bool handshake_started = false;
  while (true)
  {
    if (Serial.available() > 0)
    {
      char ch = (char)Serial.read();
      if (!handshake_started)
      {
        handshake_started = (ch == 'x');
      }
      else if (ch == '\n' || ch == '\r')
      {
        break;
      }
      else
      {
        handshake_started = (ch == 'x');
      }
    }
  }
  delay(20);
  while (Serial.available() > 0)
    Serial.read();
  Serial.print("\nOK\n");

#if AM_VOL_SCALE != -1
  int SetVolScale = map(AM_VOL_SCALE, 0, 100, -120, 60);
  Set_Cmd(33, 80, 1, SetVolScale);
#endif
}

void loop()
{
  // Periodically report signal quality and 19 kHz stereo pilot status.
  if (Serial.available() == 0 && (millis() - timer) >= quality_interval_ms)
  {
    if (radio_mode == 0)
    {
      Serial.print('S');
      int16_t uStatus = 0;
      Get_Cmd(32, 133, &uStatus, 1);
      char stereo;
      if (!forced_mono)
        stereo = ((uint16_t)uStatus & (1U << 15)) ? 's' : 'm';
      else
        stereo = ((uint16_t)uStatus & (1U << 15)) ? 'S' : 'M';
      Serial.print(stereo);

      int16_t uQuality[6] = {0};
      Get_Cmd(32, 128, uQuality, 6);
      if ((uint16_t)uQuality[0] == 0xFFFA)
      {
        Serial.print("0,0,0\n");
        timer = millis();
        return;
      }
      if (uQuality[1] > 1200)
        uQuality[1] = 1200;
      Serial.print(uQuality[1] / 10, DEC);
      Serial.print(',');
      if (uQuality[2] > 1000)
        uQuality[2] = 1000;
      Serial.print(uQuality[2] / 10, DEC);
      Serial.print(',');
      Serial.print(uQuality[3] / 10, DEC);
      Serial.print('\n');
      timer = millis();
    }
    else if (radio_mode == 1)
    {
      Serial.print("Sm");
      int16_t uQuality[4] = {0};
      Get_Cmd(33, 128, uQuality, 4);
      Serial.print(uQuality[1] / 10, DEC);
      Serial.print(',');
      uQuality[2] = uQuality[2] / 5;
      Serial.print(uQuality[2] / 10, DEC);
      Serial.print(',');
      Serial.print(uQuality[3] / 10, DEC);
      Serial.print('\n');
      timer = millis();
    }
  }

  if (Serial.available() == 0 && radio_mode == 0)
  {
    if ((millis() - timer_RDS) >= RDS_TIMER_INTERVAL)
    {
      get_RDS();
      timer_RDS = millis();
    }
  }

  if (Serial.available() > 0)
  {
    buff[buff_pos] = (char)Serial.read();
    if (buff[buff_pos] == '\r')
      return;
    if (buff[buff_pos] != '\n' && buff_pos != SERIAL_BUFFER_SIZE - 1)
      buff_pos++;
    else
    {
      buff[buff_pos] = 0x00;
      buff_pos = 0;

      switch (buff[0])
      {
      case 'x':
        Serial.println("OK");
        break;

      case 'Y': // Audio volume scaler (0 = mute, 1..100 = -59.9..+5.0 dB)
        volume = atoi(buff + 1);
        if (volume == 0)
        {
          Set_Cmd(48, 11, 1, 1); // mute
        }
        else
        {
          Set_Cmd(48, 11, 1, 0); // unmute
          int Setvolume = map(volume, 0, 100, -599, 50);
          Set_Cmd(48, 10, 1, Setvolume);
        }
        Serial.print("Y");
        Serial.println(volume);
        break;

      case 'S':
        if (buff[1] == 'a')
        {
          scan_start = (uint16_t)((atol(buff + 2) + 5L) / 10L);
          AM_start_scan = (uint16_t)atol(buff + 2);
        }
        else if (buff[1] == 'b')
        {
          scan_end = (uint16_t)((atol(buff + 2) + 5L) / 10L);
          AM_scan_end = (uint16_t)atol(buff + 2);
        }
        else if (buff[1] == 'c')
        {
          scan_step = (uint16_t)((atol(buff + 2) + 5L) / 10L);
          AM_scan_step = (uint16_t)atol(buff + 2);
        }
        else if (buff[1] == 'f')
        {
          scan_filter = (uint8_t)atol(buff + 2);
        }
        else if (buff[1] == 'w')
        {
          scan_bandwidth_hz = (uint32_t)atol(buff + 2);
        }
        else if (buff[1] == 'z')
        {
          (void)atoi(buff + 2);
        }
        else if (scan_start > 0 && scan_end > 0 && scan_step > 0)
        {
          if (buff[1] == 'm')
            scan(true); // Multiple (continuous) scan
          else
            scan(false); // Single scan
        }
        break;

      case 'H':
      {
        uint8_t value = (uint8_t)atoi(buff + 1);
        if (value == 0)
          autosquelch = false;
        else if (value == 1)
          autosquelch = true;
        else
          autosquelch = !autosquelch;
        Serial.print('H');
        Serial.println(autosquelch ? '1' : '0');
        break;
      }

      case 'J':
      {
        uint8_t value = (uint8_t)atoi(buff + 1);
        if (value == 0)
          dx_scan = false;
        else if (value == 1)
          dx_scan = true;
        Serial.print('J');
        Serial.println(dx_scan ? '1' : '0');
        break;
      }

      case 'K':
      {
        uint8_t value = (uint8_t)atoi(buff + 1);
        if (value < 31)
          scan_hold = value;
        Serial.print('K');
        Serial.println(scan_hold);
        break;
      }

      case 'I': // Quality status push period in ms
      {
        long val = atol(buff + 1);
        if (val > 0 && val <= 60000L)
          quality_interval_ms = (uint16_t)val;
        Serial.print('I');
        Serial.println(quality_interval_ms);
        break;
      }

      case 'B':
        forced_mono = (int8_t)atol(buff + 1);
        Set_Cmd(32, 66, 1, forced_mono == 1 ? 2 : 0);
        Serial.print('B');
        Serial.print(forced_mono ? '1' : '0');
        Serial.print('\n');
        break;

      case 'N':
        break;

      case 'M':
        mode = (int8_t)atol(buff + 1);
        if (mode == 0)
        {
          if (MODF_FREQ == 0)
            MODF_FREQ = 87500;
          Set_Cmd(32, 1, 2, 1, (uint16_t)(MODF_FREQ / 10UL));
          Serial.println("M0");
          Serial.print('T');
          Serial.println(MODF_FREQ);
          if (Filter_AM != 16)
            Filter_AM = current_filter;
          if (Filter_FM == 16)
            Filter_FM = -1;
          current_filter = Filter_FM;
          set_fm_bandwidth_filter(current_filter);
          radio_mode = 0;
        }
        else
        {
          if (MODA_FREQ == 0)
            MODA_FREQ = 558;
          Set_Cmd(33, 1, 2, 1, (uint16_t)MODA_FREQ);
          Serial.println("M1");
          Serial.print('T');
          Serial.println(MODA_FREQ);
          Filter_FM = current_filter;
          if (Filter_AM == 16)
            Filter_AM = 1;
          current_filter = Filter_AM;
          set_am_bandwidth_filter(current_filter);
          radio_mode = 1;
        }
        Serial.print('F');
        Serial.println(current_filter);
        Serial.print('V');
        Serial.println(LevelOffset);
        break;

      case 'T': // Tune to frequency (FM: 65000..108000 kHz, AM: 144..26999 kHz)
        freq = (uint32_t)atol(buff + 1);
        REG_FREQ = freq;
        if ((REG_FREQ >= 65000UL) && (REG_FREQ <= 108000UL))
        {
          Set_Cmd(32, 1, 2, 1, (uint16_t)(REG_FREQ / 10UL));
          Serial.println("M0");
          Serial.print('T');
          Serial.println(REG_FREQ);
          if (radio_mode == 1)
          {
            if (Filter_AM != 16)
              Filter_AM = current_filter;
            if (Filter_FM == 16)
              Filter_FM = -1;
            current_filter = Filter_FM;
            set_fm_bandwidth_filter(current_filter);
          }
          radio_mode = 0;
          MODF_FREQ = REG_FREQ;
        }
        else if ((REG_FREQ >= 144UL) && (REG_FREQ <= 26999UL))
        {
          Set_Cmd(33, 1, 2, 1, (uint16_t)REG_FREQ);
          Serial.println("M1");
          Serial.print('T');
          Serial.println(REG_FREQ);
          if (radio_mode == 0)
          {
            if (Filter_FM != 16)
              Filter_FM = current_filter;
            if (Filter_AM == 16)
              Filter_AM = 1;
            current_filter = Filter_AM;
            set_am_bandwidth_filter(current_filter);
          }
          radio_mode = 1;
          MODA_FREQ = REG_FREQ;
        }
        Serial.print('F');
        Serial.println(current_filter);
        Serial.print('V');
        Serial.println(LevelOffset);
        break;

      case 'F': // Select FIR filter (-1 = adaptive, 0..15 = fixed table index)
        current_filter = (int8_t)atoi(buff + 1);
        if (radio_mode == 0)
          set_fm_bandwidth_filter(current_filter);
        else
          set_am_bandwidth_filter(current_filter);
        Serial.print('F');
        Serial.println(buff + 1);
        break;

      case 'W': // Bandwidth in Hz (0 = adaptive on FM / current filter on AM)
      {
        uint32_t bandwidth_hz = (uint32_t)atol(buff + 1);
        set_bandwidth_hz(bandwidth_hz);
        Serial.print('W');
        Serial.println(bandwidth_hz);
        break;
      }

      case 'V': // AM LNA alignment / FM analog radio sound gain
        LevelOffset = atoi(buff + 1);
        Level = map(LevelOffset, 0, 127, 0, 360);
        if (radio_mode == 1)
        {
          Set_Cmd(33, 12, 1, Level);
        }
        else
        {
          AudioLevel = atoi(buff + 1);
          LevelA = map(AudioLevel, 0, 127, 0, 60);
          Set_Cmd(32, 80, 1, LevelA);
        }
        Serial.print('V');
        Serial.println(buff + 1);
        break;

      case 'Q': // AM audio volume scaler
        Squelch = (int8_t)atoi(buff + 1);
        if (Squelch != -1 && AM_VOL_SCALE == -1)
        {
          int Setsquelch = map(Squelch, 0, 100, -120, 60);
          Set_Cmd(33, 80, 1, Setsquelch);
          Serial.print("Q");
          Serial.println(Squelch);
        }
        break;

      case 'D': // De-emphasis / MPX mode
        nDeemphasis = atoi(buff + 1);
        Serial.print("D");
        Set_Deempasis((uint8_t)nDeemphasis);
        Serial.println(nDeemphasis);
        break;

      case 'E': // I2C diagnostics: last write error, last read bytes/expected bytes
        Serial.print('E');
        Serial.print(last_i2c_write_error);
        Serial.print(',');
        Serial.print(last_i2c_read_len);
        Serial.print('/');
        Serial.println(last_i2c_read_expected);
        break;

      case 'e': // 7-bit I2C bus address scan
        Serial.print('e');
        Wire.setWireTimeout(5000UL, true);
        for (uint8_t addr = 1; addr < 127; addr++)
        {
          Wire.beginTransmission(addr);
          if (Wire.endTransmission() == 0)
          {
            Serial.print(',');
            if (addr < 16)
              Serial.print('0');
            Serial.print(addr, HEX);
          }
        }
        Wire.setWireTimeout(TEF_I2C_TIMEOUT_US, true);
        Serial.println();
        break;

      case 'G':
#if TEF_G_CMD_MODE == TEF_G_CMD_MODE_IF_RF
        RFplus = buff[1] ? (int8_t)constrain(buff[1] - '0', 0, 1) : 0;
        IFplus = (buff[1] && buff[2]) ? (int8_t)constrain(buff[2] - '0', 0, 1) : 0;
        Set_IF_RF((uint8_t)RFplus, (uint8_t)IFplus);
        Serial.print('G');
        Serial.print(RFplus);
        Serial.println(IFplus);
#else
        CEQ_en = buff[1] ? (int8_t)constrain(buff[1] - '0', 0, 1) : 0;
        IMS_en = (buff[1] && buff[2]) ? (int8_t)constrain(buff[2] - '0', 0, 1) : 0;
        Apply_CEQ_IMS((uint8_t)CEQ_en, (uint8_t)IMS_en);
        Serial.print('G');
        Serial.print(CEQ_en);
        Serial.println(IMS_en);
#endif
        break;

      case 'A': // AGC threshold
        Serial.print('A');
        AGC_tress = (int8_t)atoi(buff + 1);
        Set_AGC_tresshold((uint8_t)AGC_tress);
        Serial.println(AGC_tress);
        break;

      case 'C': // Legacy TEF-GTK cEQ / iMS toggle
        Serial.print('C');
        if (buff[1] == '0')
        {
          Set_Cmd(32, 22, 1, 1); // ChannelEqualizer on
          Set_Cmd(32, 20, 1, 1); // MphSuppression on
          Serial.print("0");
        }
        else if (buff[1] == '1')
        {
          Set_Cmd(32, 22, 1, 0); // ChannelEqualizer off
          Serial.print("1");
        }
        else if (buff[1] == '2')
        {
          Set_Cmd(32, 20, 1, 0); // MphSuppression off
          Serial.print("2");
        }
        Serial.print('\n');
        break;

      case 'Z':
#if TEF_G_CMD_MODE == TEF_G_CMD_MODE_IF_RF
        Serial.print('Z');
        if (buff[1] == '0')
        {
          dsp_write_data(INIT_SET1);
          Serial.print("0");
        }
        else if (buff[1] == '1')
        {
          dsp_write_data(INIT_SET2);
          Serial.print("1");
        }
        else if (buff[1] == '2')
        {
          dsp_write_data(INIT_SET3);
          Serial.print("2");
        }
        else if (buff[1] == '3')
        {
          dsp_write_data(INIT_SET4);
          Serial.print("3");
        }
        else
        {
          Serial.print("4");
        }
        Serial.print('\n');
        Set_AGC_tresshold((uint8_t)AGC_tress);
        Set_IF_RF((uint8_t)RFplus, (uint8_t)IFplus);
        Set_Deempasis((uint8_t)nDeemphasis);
#else
      {
        // Single-SMA module has no antenna switch: echo 0..3 for protocol compatibility.
        uint8_t ant = (uint8_t)constrain(atoi(buff + 1), 0, 3);
        Serial.print('Z');
        Serial.println(ant);
      }
#endif
        break;

      case 'X': // Shutdown & soft reset
        Set_Cmd(64, 1, 1, 1);
        TWCR = 0; // Release hardware I2C SDA/SCL lines
        Serial.println("X");
        delay(10);
        asm("jmp 0");
        break;
      }
    }
  }
}
