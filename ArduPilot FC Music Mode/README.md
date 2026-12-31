The following file is placed in the ArduCopter folder of the ArduPilot firmware downloaded from online sources. 
Other files have been modified (I have not included them), mostly to activate this file properly, as ArduPilot explicitly supports custom flight modes.
Though some files like the parameter tree IDs and radio handling might have some changes, I still did not include them.

I feel like I should say this: do NOT add this file to stock ArduPilot code and build (and flash). 
The intended purpose will not work, as the file would not be activated (by the aforementioned modified files), and you risk damaging hardware.

Additionally, this code was adapted from the ESP32 Emulator code with the help of OpenAI's Codex, so that I wouldn't accidentally damage anything in the process due to human error.
