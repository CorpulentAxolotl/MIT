Servo&Motors.ino is a file that I flash to my STM32F405 Feather Express inside my to-be VTOL aircraft to test motors and servos using my RadioMaster Pocket Transmitter's joysticks

3DVisual.py and orientation.ino work together to give an attitude visualizer. Orientation pulls data from the gyro and converts it into standard units, feeds it into my computer's local serial port,
then the Python script reads that serial and gives a nice visual.
