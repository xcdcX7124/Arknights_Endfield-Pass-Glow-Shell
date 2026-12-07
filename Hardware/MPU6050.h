#ifndef __MPU6050_H
#define __MPU6050_H

#include <stdint.h>

/*
 * Motion interrupt tuning.
 *
 * MPU6050_MOTION_THRESHOLD is written to MOT_THR. Per the MPU-6000/MPU-6050
 * Product Specification, MOT_THR uses 1 mg per LSB.
 *
 * MPU6050_MOTION_DURATION_MS is written to MOT_DUR. Per the register map,
 * MOT_DUR uses 1 ms per LSB.
 *
 * MPU6050_MOTION_COUNT_DECREMENT is written to MOT_COUNT[1:0]:
 * 0 resets the counter on a non-qualifying sample; 1, 2 and 3 decrement it
 * by 1, 2 and 4 respectively.
 *
 * The 0x00 threshold, duration and decrement values below are register reset
 * values, not experimentally validated motion settings.
 */
#define MPU6050_MOTION_THRESHOLD          0x08U
#define MPU6050_MOTION_DURATION_MS        0x64U
#define MPU6050_MOTION_COUNT_DECREMENT    0x01U

/*
 * AFS_SEL = 3 (+/-16 g), ACCEL_HPF = 1 (DHPF on, 5 Hz).
 * The DHPF is in the signal path used by the motion detector.
 */
#define MPU6050_MOTION_ACCEL_CONFIG       0x19U

#define MPU6050_MOTION_INT_STATUS_BIT     0x40U

/*
 * Motion detection uses the accelerometer DHPF path, so all accelerometer
 * axes stay active. TEMP_DIS=1 and the three gyroscope axes are set to
 * standby; CLKSEL=0 selects the internal 8 MHz oscillator.
 *
 * PWR_MGMT_2: STBY_XA=bit5, STBY_YA=bit4, STBY_ZA=bit3,
 * STBY_XG=bit2, STBY_YG=bit1, STBY_ZG=bit0. Therefore 0x07 puts only the
 * three gyroscopes in standby and leaves all accelerometer axes active.
 */
#define MPU6050_PWR_MGMT_1_ACCEL_ONLY     0x08U
#define MPU6050_PWR_MGMT_2_ACCEL_ONLY     0x07U

void MPU6050_WriteReg(uint8_t RegAddress, uint8_t Data);
uint8_t MPU6050_ReadReg(uint8_t RegAddress);
uint8_t MPU6050_WriteRegChecked(uint8_t RegAddress, uint8_t Data);
uint8_t MPU6050_ReadRegChecked(uint8_t RegAddress, uint8_t *Data);

void MPU6050_Init(void);
uint8_t MPU6050_GetID(void);
void MPU6050_GetData(int16_t *AccX, int16_t *AccY, int16_t *AccZ,
						int16_t *GyroX, int16_t *GyroY, int16_t *GyroZ);

uint8_t MPU6050_SetMotionThreshold(uint8_t Threshold);

/* Call with the shared I2C mutex held. Returns 1 after register verification. */
uint8_t MPU6050_MotionInit(void);

#endif

