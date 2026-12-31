#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_ISM330DHCX.h>
#include <MadgwickAHRS.h>

Adafruit_ISM330DHCX imu;
Madgwick filter;

constexpr uint8_t IMU_ADDRESS = 0x6A;
constexpr float SAMPLE_RATE_HZ = 104.0f;
constexpr uint32_t SAMPLE_PERIOD_US =
    static_cast<uint32_t>(1000000.0f / SAMPLE_RATE_HZ);

uint32_t previousSample = 0;
uint8_t printDivider = 0;

void setup() {
  Serial.begin(115200);

  // Wait at most 3 seconds for Serial Monitor
  uint32_t serialStart = millis();
  while (!Serial && millis() - serialStart < 3000) {
    delay(10);
  }

  Wire.begin();
  Wire.setClock(100000);
  delay(100);

  Serial.println("Starting ISM330DHCX...");

  if (!imu.begin_I2C(IMU_ADDRESS, &Wire)) {
    Serial.println("Failed to find ISM330DHCX at 0x6A!");
    Serial.println("Check the STEMMA QT cable and power.");

    while (true) {
      delay(100);
    }
  }

  imu.setAccelRange(LSM6DS_ACCEL_RANGE_4_G);

  imu.setGyroRange(LSM6DS_GYRO_RANGE_500_DPS);

  imu.setAccelDataRate(LSM6DS_RATE_104_HZ);
  imu.setGyroDataRate(LSM6DS_RATE_104_HZ);

  filter.begin(SAMPLE_RATE_HZ);

  previousSample = micros();

  Serial.println("ISM330DHCX initialized.");
}

void loop() {
  uint32_t now = micros();

  if ((uint32_t)(now - previousSample) < SAMPLE_PERIOD_US) {
    return;
  }

  previousSample += SAMPLE_PERIOD_US;

  sensors_event_t accel;
  sensors_event_t gyro;
  sensors_event_t temp;

  imu.getEvent(&accel, &gyro, &temp);

  constexpr float RAD_TO_DEG_F = 57.2957795f;

  float sensorAx = accel.acceleration.x;
  float sensorAy = accel.acceleration.y;
  float sensorAz = accel.acceleration.z;

  float sensorGx = gyro.gyro.x * RAD_TO_DEG_F;
  float sensorGy = gyro.gyro.y * RAD_TO_DEG_F;
  float sensorGz = gyro.gyro.z * RAD_TO_DEG_F;

  float ax =  sensorAy;
  float ay =  sensorAx;
  float az = -sensorAz;

  float gx =  sensorGy;
  float gy =  sensorGx;
  float gz = -sensorGz;
  filter.updateIMU(gx, gy, gz, ax, ay, az);

  if (++printDivider >= 5) {
    printDivider = 0;
    Serial.print(filter.getRoll(), 2);
    Serial.print(",");
    Serial.print(filter.getPitch(), 2);
    Serial.print(",");
    Serial.println(filter.getYaw(), 2);
  }
}
