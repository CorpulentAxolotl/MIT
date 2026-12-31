#include <Servo.h>
#include <AlfredoCRSF.h>
#include <dshot_stm32f4.h>
#include <vector>

AlfredoCRSF crsf;

static constexpr uint8_t LEFT_SERVO_PIN = PB9;  // Right: PC3, Left PB9
static constexpr uint8_t RIGHT_SERVO_PIN = PC3;  // Right: PC3, Left PB9
static constexpr int MIN_PULSE_US = 500;
static constexpr int MAX_PULSE_US = 2500;

Servo leftServoMotor;
Servo rightServoMotor;

static std::vector<uint8_t> pins1 = {PC_7};
static std::vector<uint8_t> pins2 = {PB_8};

static const uint32_t FREQUENCY = 1000;

static Stm32F4Dshot dshot;
static float motorValues[2] = {0, 0};

extern "C" void DMA2_Stream1_IRQHandler()
{
    dshot.handleDmaIrqStream1();
}

extern "C" void DMA2_Stream2_IRQHandler()
{
    dshot.handleDmaIrqStream2();
}


void setup()
{
    Serial.begin(115200);
    Serial.setTimeout(100);

    leftServoMotor.attach(LEFT_SERVO_PIN);
    leftServoMotor.writeMicroseconds(1500);
    rightServoMotor.attach(RIGHT_SERVO_PIN);
    rightServoMotor.writeMicroseconds(1500);

    Serial3.begin(420000);
    crsf.begin(Serial3);
    dshot.begin(pins1, pins2);
    
    const uint32_t startTime = millis();

    while (millis() - startTime < 5000) {
        dshot.write(motorValues);
        delayMicroseconds(1000);
    }
}

void loop()
{
    
    crsf.update();
    // Read Channel 1 (Roll/Steering) value (typically 1000 to 2000)
    int ch1 = crsf.getChannel(1);
    Serial.print("Left: ");
    Serial.print(ch1);
    Serial.print(" | ");
    leftServoMotor.writeMicroseconds(ch1);
    int ch2 = crsf.getChannel(2);
    Serial.print("Right: ");
    Serial.println(ch2);
    rightServoMotor.writeMicroseconds(ch2);

    float ch3 = (float) crsf.getChannel(3);
    motorValues[0] = max((ch3 - 1000)/1000/5, 0);
    float ch4 = (float) crsf.getChannel(4);
    motorValues[1] = max((ch4 - 1000)/1000/5, 0); // might be very unsafe but ok
    dshot.write(motorValues);

    Serial.print("CH3: ");
    Serial.print(ch3);
    Serial.print(" | CH4: ");
    Serial.print(ch4);
    Serial.print(" | Motor 1: ");
    Serial.print(motorValues[0], 3);
    Serial.print(" | Motor 2: ");
    Serial.println(motorValues[1], 3);
    delay(10);
}
