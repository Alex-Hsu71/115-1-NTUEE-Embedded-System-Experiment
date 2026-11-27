/* On-board LSM6DSL accelerometer (I2C2, PB10/PB11) for measuring board tilt. */
#ifndef IMU_H
#define IMU_H

/* Returns 0, or a negative code: -1 I2C init, -2 WHO_AM_I mismatch, -3 config write. */
int imu_init(void);

/* Averages n accelerometer samples (about 10 ms apart, board must be still) into a[] in g.
 * Returns 0 or -1 on an I2C error. Blocks for about n * 10 ms; call from a low-priority task. */
int imu_read_accel_avg(float a[3], int n);

#endif /* IMU_H */
