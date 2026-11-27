/* LSM6DSL accelerometer over I2C2 (see imu.h). Registers: LSM6DSL datasheet DS11353. */
#include "imu.h"

#include "cmsis_os.h"
#include "main.h"

#define LSM6DSL_ADDR      0xD4u   /* 8-bit address, SA0 low (B-L4S5I-IOT01A) */
#define LSM6DSL_ADDR_ALT  0xD6u
#define REG_WHO_AM_I      0x0Fu
#define WHO_AM_I_VALUE    0x6Au
#define REG_CTRL1_XL      0x10u
#define REG_CTRL3_C       0x12u
#define REG_OUTX_L_XL     0x28u
#define CTRL1_XL_104HZ_2G 0x40u   /* ODR 104 Hz, +-2 g                        */
#define CTRL3_C_BDU_INC   0x44u   /* block data update + register auto-increment */
#define MG_PER_LSB        0.061f  /* +-2 g full scale                         */

/* I2C2 kernel clock = PCLK1 = 120 MHz. PRESC 11 (100 ns), SCLL = SCLH = 5.0 us,
 * SDADEL 2, SCLDEL 4: standard mode, about 95 kHz. */
#define I2C2_TIMING       0xB0423131u
/* Polled transfers can be preempted by the audio/KWD tasks; a byte takes ~0.1 ms. */
#define IMU_I2C_TIMEOUT_MS 100u

static I2C_HandleTypeDef hi2c2;
static uint16_t addr = LSM6DSL_ADDR;

static int reg_write(uint8_t reg, uint8_t v)
{
  return HAL_I2C_Mem_Write(&hi2c2, addr, reg, I2C_MEMADD_SIZE_8BIT, &v, 1, IMU_I2C_TIMEOUT_MS) == HAL_OK ? 0 : -1;
}

static int reg_read(uint8_t reg, uint8_t *buf, uint16_t n)
{
  return HAL_I2C_Mem_Read(&hi2c2, addr, reg, I2C_MEMADD_SIZE_8BIT, buf, n, IMU_I2C_TIMEOUT_MS) == HAL_OK ? 0 : -1;
}

int imu_init(void)
{
  /* PB10/PB11 are already AF4 open-drain from MX_GPIO_Init. */
  __HAL_RCC_I2C2_CLK_ENABLE();
  hi2c2.Instance = I2C2;
  hi2c2.Init.Timing = I2C2_TIMING;
  hi2c2.Init.OwnAddress1 = 0;
  hi2c2.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c2.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c2.Init.OwnAddress2 = 0;
  hi2c2.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c2.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c2.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c2) != HAL_OK) return -1;
  HAL_I2CEx_ConfigAnalogFilter(&hi2c2, I2C_ANALOGFILTER_ENABLE);

  uint8_t who = 0;
  if (reg_read(REG_WHO_AM_I, &who, 1) != 0 || who != WHO_AM_I_VALUE) {
    addr = LSM6DSL_ADDR_ALT;
    if (reg_read(REG_WHO_AM_I, &who, 1) != 0 || who != WHO_AM_I_VALUE) return -2;
  }
  if (reg_write(REG_CTRL3_C, CTRL3_C_BDU_INC) != 0) return -3;
  if (reg_write(REG_CTRL1_XL, CTRL1_XL_104HZ_2G) != 0) return -3;
  osDelay(50);  /* let the first samples settle after power-up */
  return 0;
}

int imu_read_accel_avg(float a[3], int n)
{
  float s[3] = {0.0f, 0.0f, 0.0f};
  for (int k = 0; k < n; k++) {
    uint8_t b[6];
    if (reg_read(REG_OUTX_L_XL, b, 6) != 0) return -1;
    for (int i = 0; i < 3; i++) s[i] += (float)(int16_t)(b[2 * i] | (b[2 * i + 1] << 8));
    osDelay(10);
  }
  for (int i = 0; i < 3; i++) a[i] = s[i] / (float)n * MG_PER_LSB / 1000.0f;
  return 0;
}
