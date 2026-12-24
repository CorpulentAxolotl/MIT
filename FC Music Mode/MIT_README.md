The following file is placed in the ArduCopter folder of the ArduPilot firmware downloaded from online sources. 
Other files have been modified (I have not included them), mostly to activate this file properly, as ArduPilot explicitly supports custom flight modes.

I feel like I should say this: do NOT add this file to stock ArduPilot code and build (and flash). 
Though you probably don't risk anything, the intended purpose will not work, as the file would not be activated (by the aforementioned modified files).

Additionally, this code was adapted from the ESP32 Emulator code with the help of OpenAI's Codex, as the possibility of dangerously messing up is too great for me to test my skill.
