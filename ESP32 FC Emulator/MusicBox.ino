#include <DShotRMT.h>
#include <SPI.h>
#include <SD.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// Pin configuration

constexpr uint8_t ESC_PINS[] = {26, 25, 32, 33};
constexpr int ESC_COUNT = 4;

constexpr uint8_t SD_SCK  = 18;
constexpr uint8_t SD_MISO = 19;
constexpr uint8_t SD_MOSI = 23;
constexpr uint8_t SD_CS   = 21;
constexpr uint32_t SD_SPI_HZ = 1000000;
constexpr uint32_t SD_CHECK_INTERVAL_MS = 500;


// Music mode state variable
bool musicModeActive = 0;
bool sdCardReadable = false;
uint32_t nextSdCheckMs = 0;

// Custom AM32 music-firmware protocol. These values are not safe to send to an
// ESC running official AM32, BLHeli, or another standard DShot implementation

constexpr uint16_t COMMAND_ENTER_MUSIC = 15;
constexpr uint16_t COMMAND_REST        = 88;
constexpr uint16_t COMMAND_EXIT_MUSIC  = 89;

// ESC stops sustaining a note after 2000 ms. Leave ample margin for SD-card
// reads and other ESP32 scheduling delays
constexpr uint32_t NOTE_REFRESH_MS = 1000;

// AM32 requires six consecutive music-mode entry commands, have 4 redundant for safety
constexpr uint8_t MUSIC_MODE_COMMAND_REPEATS = 10;
constexpr uint32_t MUSIC_MODE_COMMAND_GAP_US = 1000;
constexpr uint32_t DSHOT_ZERO_PERIOD_MS = 1;

// Delay required after entering or exiting music mode
constexpr uint32_t MODE_CHANGE_DELAY_MS = 3000;

// 11-bit DShot value range: 0-47 are commands and 48-2047 are values
class Esp32DShotEsc {
 public:
  explicit Esp32DShotEsc(uint8_t pin)
      : dshot(pin, DSHOT600, false) {}

  bool begin() {
    return dshot.begin().success;
  }

  void sendRaw11Bit(uint16_t value) {
    if (value <= DSHOT_CMD_MAX_VALUE) {
      dshot.sendCustomCommand(value, 1, 0);
    } else {
      dshot.sendThrottle(value);
    }
  }

 private:
  DShotRMT dshot;
};

Esp32DShotEsc esc0(ESC_PINS[0]);
Esp32DShotEsc esc1(ESC_PINS[1]);
Esp32DShotEsc esc2(ESC_PINS[2]);
Esp32DShotEsc esc3(ESC_PINS[3]);

Esp32DShotEsc* escs[ESC_COUNT] = {
  &esc0,
  &esc1,
  &esc2,
  &esc3
};

SemaphoreHandle_t dshotMutex = nullptr;
TaskHandle_t dshotKeepaliveTaskHandle = nullptr;
volatile bool dshotZeroKeepaliveEnabled = false;

void sendToAllEscs(uint16_t value) {
  if (dshotMutex != nullptr) {
    xSemaphoreTake(dshotMutex, portMAX_DELAY);
  }
  for (int escIndex = 0; escIndex < ESC_COUNT; escIndex++) {
    escs[escIndex]->sendRaw11Bit(value);
  }
  if (dshotMutex != nullptr) {
    xSemaphoreGive(dshotMutex);
  }
}

void sendMusicModeCommand(uint16_t command) {
  for (uint8_t repeat = 0; repeat < MUSIC_MODE_COMMAND_REPEATS; ++repeat) {
    sendToAllEscs(command);
    delayMicroseconds(MUSIC_MODE_COMMAND_GAP_US);
  }
}

void dshotKeepaliveTask(void* parameter) {
  (void)parameter;
  for (;;) {
    if (dshotZeroKeepaliveEnabled) {
      xSemaphoreTake(dshotMutex, portMAX_DELAY);
      // Recheck after taking the mutex. This closes the race where music mode
      // is requested while this task is waiting behind another transmission.
      if (dshotZeroKeepaliveEnabled) {
        for (int escIndex = 0; escIndex < ESC_COUNT; ++escIndex) {
          escs[escIndex]->sendRaw11Bit(0);
        }
      }
      xSemaphoreGive(dshotMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(DSHOT_ZERO_PERIOD_MS));
  }
}

void setDshotZeroKeepalive(bool enabled) {
  dshotZeroKeepaliveEnabled = enabled;
  if (!enabled && dshotMutex != nullptr) {
    // wait for any zero frame already in progress to finish.
    xSemaphoreTake(dshotMutex, portMAX_DELAY);
    xSemaphoreGive(dshotMutex);
  }
}


// Player states

enum class PlayerState {
  STOPPED,
  PLAYING,
  PAUSED
};

enum class ModeTransition {
  NONE,
  ENTERING,
  EXITING
};

PlayerState playerState = PlayerState::STOPPED;
ModeTransition modeTransition = ModeTransition::NONE;


// Song state

File song;

int songNumber = 1;
int tempoBpm = -1;

struct EscState {
  bool noteActive = false;
  int currentNote = -1;
};

EscState motorState[ESC_COUNT];

uint32_t eventEndMs = 0;
uint32_t nextRefreshMs = 0;
uint32_t pausedRemainingMs = 0;

uint32_t modeTransitionEndMs = 0;


// Function declarations

int noteToPianoKey(const String& note);

bool openSong(int number);
bool readNextNote();

void updateMusicPlayer();
void startNote(int note, uint32_t durationMs, int escNumber);
void silenceNote(int escNumber);

void skipSong();
void replaySong();

void pausePlayback();
void resumePlayback();
void stopPlayback();

void beginEnterMusicMode();
void beginExitMusicMode();
void updateModeTransition();
void updateSdCardState();
bool mountSdCard();
void resetPlayerState();
void setDshotZeroKeepalive(bool enabled);

void readReceiverCommands();
void handleCommand(char command);

bool timeReached(uint32_t currentTime, uint32_t targetTime);


// Setup

void setup() {
  Serial.begin(115200);


  // Initialize SD card SPI

  // Keep CS inactive while the SPI bus and card power settle
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  delay(100);

  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

  sdCardReadable = mountSdCard();
  if (!sdCardReadable) {
    Serial.println("SD initialization failed.");
    Serial.println("Check: SCK=18, MISO=19, MOSI=23, CS=21.");
    Serial.println("Use a FAT16/FAT32 card and a 5 V-compatible SD module.");
  } else {
    Serial.println("SD initialized.");
    Serial.print("Card size: ");
    Serial.print(SD.cardSize() / (1024ULL * 1024ULL));
    Serial.println(" MB");
  }

  // Initialize DShot

  for (int i = 0; i < ESC_COUNT; i++ ) {
    if (!escs[i]->begin()) {
      Serial.print("DShot initialization failed for esc ");
      Serial.println(i);

      while (true) {
        delay(1000);
      }
    }
  }
  

  Serial.println("DShot initialized.");

  // Keep valid zero-throttle frames flowing long enough to arm AM32.
  // The firmware currently requires more than one full second of frames.
  for (int i = 0; i < 3000; ++i) {
    for (int escIndex = 0; escIndex < ESC_COUNT; escIndex++) {
      escs[escIndex]->sendRaw11Bit(0);
    }
    delayMicroseconds(1000);
  }

  dshotMutex = xSemaphoreCreateMutex();
  if (dshotMutex == nullptr) {
    Serial.println("Failed to create DShot mutex.");
    while (true) {
      sendToAllEscs(0);
      delayMicroseconds(1000);
    }
  }

  BaseType_t taskCreated = xTaskCreatePinnedToCore(
    dshotKeepaliveTask,
    "dshot-zero",
    2048,
    nullptr,
    2,
    &dshotKeepaliveTaskHandle,
    0
  );
  if (taskCreated != pdPASS) {
    Serial.println("Failed to create DShot keepalive task.");
    while (true) {
      sendToAllEscs(0);
      delayMicroseconds(1000);
    }
  }
  setDshotZeroKeepalive(true);

  nextSdCheckMs = millis() + SD_CHECK_INTERVAL_MS;
  if (sdCardReadable) {
    beginEnterMusicMode();
  }

  Serial.println();
  Serial.println("Commands:");
  Serial.println("  n = next song");
  Serial.println("  r = replay song");
  Serial.println("  p = pause/resume");
  Serial.println();

}


// main loop
void loop() {
  readReceiverCommands();
  updateSdCardState();
  updateModeTransition();
  updateMusicPlayer();
}

void readReceiverCommands() {
  while (Serial.available() > 0) {
    char command = Serial.read();

    // Ignore line endings sent by the Serial Monitor.
    if (command == '\r' || command == '\n') {
      continue;
    }

    handleCommand(command);
  }
}

void handleCommand(char command) {
  switch (command) {
    case 'n':
    case 'N':
      if (!musicModeActive || modeTransition != ModeTransition::NONE) {
        Serial.println("Next ignored: music mode is not ready.");
        break;
      }
      Serial.println("Command: next song");
      skipSong();
      break;

    case 'r':
    case 'R':
      if (!musicModeActive || modeTransition != ModeTransition::NONE) {
        Serial.println("Replay ignored: music mode is not ready.");
        break;
      }
      Serial.println("Command: replay song");
      replaySong();
      break;

    case 'p':
    case 'P':
      if (!musicModeActive || modeTransition != ModeTransition::NONE) {
        Serial.println("Pause/resume ignored: music mode is not ready.");
        break;
      }
      if (playerState == PlayerState::PLAYING) {
        Serial.println("Command: pause");
        pausePlayback();
      } else if (playerState == PlayerState::PAUSED) {
        Serial.println("Command: resume");
        resumePlayback();
      }
      break;

    default:
      Serial.print("Unknown command: ");
      Serial.println(command);
      break;
  }
}

bool mountSdCard() {
  SD.end();
  return SD.begin(SD_CS, SPI, SD_SPI_HZ);
}

void resetPlayerState() {
  if (song) {
    song.close();
  }

  songNumber = 1;
  tempoBpm = -1;
  playerState = PlayerState::STOPPED;
  eventEndMs = 0;
  nextRefreshMs = 0;
  pausedRemainingMs = 0;

  for (int i = 0; i < ESC_COUNT; ++i) {
    motorState[i].noteActive = false;
    motorState[i].currentNote = -1;
  }
}

void updateSdCardState() {
  uint32_t now = millis();
  if (!timeReached(now, nextSdCheckMs)) {
    return;
  }
  nextSdCheckMs = now + SD_CHECK_INTERVAL_MS;

  if (sdCardReadable) {
    File root = SD.open("/");
    if (root) {
      root.close();
      return;
    }

    sdCardReadable = false;
    Serial.println("SD card became unreadable.");
  }

  // Let an in-progress transition finish before reversing direction.
  if (modeTransition != ModeTransition::NONE) {
    return;
  }

  if (musicModeActive) {
    beginExitMusicMode();
    SD.end();
    return;
  }

  if (mountSdCard()) {
    sdCardReadable = true;
    Serial.println("SD card is readable.");
    beginEnterMusicMode();
  }
}


// Mode transitions

void beginEnterMusicMode() {
  if (musicModeActive || modeTransition != ModeTransition::NONE) {
    Serial.println("Enter ignored: music mode is already active or changing.");
    return;
  }

  resetPlayerState();

  setDshotZeroKeepalive(false);

  sendMusicModeCommand(COMMAND_ENTER_MUSIC);

  musicModeActive = true;
  modeTransition = ModeTransition::ENTERING;
  modeTransitionEndMs = millis() + MODE_CHANGE_DELAY_MS;

  Serial.println("Entering music mode...");
}

void beginExitMusicMode() {
  if (!musicModeActive || modeTransition != ModeTransition::NONE) {
    Serial.println("Exit ignored: music mode is not active or is changing.");
    return;
  }

  stopPlayback();
  resetPlayerState();

  sendMusicModeCommand(COMMAND_EXIT_MUSIC);

  musicModeActive = false;
  setDshotZeroKeepalive(true);
  modeTransition = ModeTransition::EXITING;
  modeTransitionEndMs = millis() + MODE_CHANGE_DELAY_MS;

  Serial.println("Exiting music mode...");
}

void updateModeTransition() {
  if (modeTransition == ModeTransition::NONE) {
    return;
  }

  uint32_t now = millis();

  if (!timeReached(now, modeTransitionEndMs)) {
    return;
  }

  if (modeTransition == ModeTransition::ENTERING) {
    Serial.println("Music mode entered.");

    modeTransition = ModeTransition::NONE;
    if (!openSong(songNumber)) {
      songNumber = 1;

      if (!openSong(songNumber)) {
        Serial.println("song1.txt could not be opened.");
        playerState = PlayerState::STOPPED;
      }
    }

    return;
  }

  if (modeTransition == ModeTransition::EXITING) {
    Serial.println("Music mode exited.");

    modeTransition = ModeTransition::NONE;
    playerState = PlayerState::STOPPED;
  }
}


bool openSong(int number) {
  if (song) {
    song.close();
  }

  char filename[32];

  snprintf(
    filename,
    sizeof(filename),
    "/song%d.txt",
    number
  );

  song = SD.open(filename, FILE_READ);

  if (!song) {
    Serial.print(filename);
    Serial.println(" not found.");

    return false;
  }

  tempoBpm = -1;
  for (int i = 0; i < ESC_COUNT; i++) {
    motorState[i].noteActive = false;
    motorState[i].currentNote = -1;
  }
  pausedRemainingMs = 0;

  playerState = PlayerState::PLAYING;

  Serial.print("Opened ");
  Serial.println(filename);

  return true;
}

bool readNextNote() {
  while (song.available()) {
    String line = song.readStringUntil('\n');
    line.trim();

    // ignore empty lines
    if (line.length() == 0) {
      continue;
    }

    // ignore comments
    if (line.startsWith("#")) {
      continue;
    }

    // the first usable line contains the tempo
    if (tempoBpm < 0) {
      tempoBpm = line.toInt();

      if (tempoBpm <= 0) {
        Serial.print("Invalid tempo: ");
        Serial.println(line);

        return false;
      }

      Serial.print("Tempo: ");
      Serial.print(tempoBpm);
      Serial.println(" BPM");

      continue;
    }

    /*
      Expected format:

          1/4 C*4
          3/8 F#4
          1/2 Bb3
          1/4 R--
    */

    int slashPosition = line.indexOf('/');
    int spacePosition = line.indexOf(' ');

    if (
      spacePosition < 0 ||
      slashPosition < 0 ||
      spacePosition <= slashPosition + 1
    ) {
      int tPosition = line.indexOf('t');
      if (tPosition >= 0) {
        int TempoV = line.substring(tPosition+1).toInt();
        if (TempoV > 0) {
          tempoBpm = TempoV;
          
          Serial.print("Tempo: ");
          Serial.print(tempoBpm);
          Serial.println(" BPM");
          continue;
        };

      }
      Serial.print("Malformed line: ");
      Serial.println(line);
      continue;
    }

    String numeratorText =
      line.substring(0, slashPosition);

    String denominatorText =
      line.substring(slashPosition + 1, spacePosition);
    //read multiple notes
    String noteText =
      line.substring(spacePosition + 1); //concatenation of [space][3 letter note]s

    noteText.trim();
    numeratorText.trim();
    denominatorText.trim();

    int chordSize = min(static_cast<int>((noteText.length() + 1) / 4), ESC_COUNT);
    int notes[ESC_COUNT];
    bool invalidError = false;
    for (int i = 0; i < ESC_COUNT; ++i) {
      notes[i] = -1;
    }

    for (int i = 0; i < chordSize; i++) {
      String target = noteText.substring(4*i, 4*i + 3);
      if (target == "---") continue;
      notes[i] = noteToPianoKey(target);
      if (notes[i] < 0) {
        Serial.print("Invalid note: ");
        Serial.println(target);
        invalidError = true;
        break;
      }
    }

    if (invalidError) continue;

    int numerator = numeratorText.toInt();
    int denominator = denominatorText.toInt();


    if (numerator <= 0 || denominator <= 0) {
      Serial.print("Invalid duration: ");
      Serial.println(line);
      continue;
    }

    /*
      BPM describes quarter-note beats.

      Quarter note:
          60000 / tempoBpm

      Whole note:
          4 * 60000 / tempoBpm

      Fractional note:
          240000 * numerator
          ------------------
          tempoBpm * denominator
    */

    uint32_t durationMs =
      (240000ULL * static_cast<uint64_t>(numerator)) /
      (
        static_cast<uint64_t>(tempoBpm) *
        static_cast<uint64_t>(denominator)
      );

    if (durationMs == 0) {
      durationMs = 1;
    }

    Serial.print("Playing ");
    Serial.print(noteText);
    Serial.print(" for ");
    Serial.print(durationMs);
    Serial.println(" ms");
    for (int i = 0; i < ESC_COUNT; i++) {
      if (notes[i] >= 0) startNote(notes[i], durationMs, i);
    }

    /*
      Return after starting one note.

      The rest of the file will be read after that note ends.
    */
    return true;
  }

  // No more lines remain.
  return false;
}


void updateMusicPlayer() {
  if (!musicModeActive) {
    return;
  }

  if (modeTransition != ModeTransition::NONE) {
    return;
  }

  if (playerState != PlayerState::PLAYING) {
    return;
  }

  uint32_t now = millis();

  // if no note is active, read and begin the next note.
  if (!motorState[0].noteActive) {
    bool foundNote = readNextNote();

    if (!foundNote) {
      Serial.println("End of song.");
      skipSong();
    }

    return;
  }

  // check note ending before refreshing
  if (timeReached(now, eventEndMs)) {
    for (int i = 0; i < ESC_COUNT; i++) {
      motorState[i].noteActive = false;
      motorState[i].currentNote = -1;
    }

    return;
  }


  // refresh a long note before the ESC 2000 ms timeout.
  if (timeReached(now, nextRefreshMs)) {
    for (int i = 0; i < ESC_COUNT; i++) {
      if (motorState[i].currentNote >= 0) escs[i]->sendRaw11Bit(motorState[i].currentNote);
    }

    nextRefreshMs = now + NOTE_REFRESH_MS;
  }
}


void startNote(int note, uint32_t durationMs, int escNumber) {
  uint32_t now = millis();

  motorState[escNumber].currentNote = note;
  eventEndMs = now + durationMs;
  nextRefreshMs = now + NOTE_REFRESH_MS;

  motorState[escNumber].noteActive = true;

  escs[escNumber]->sendRaw11Bit(motorState[escNumber].currentNote);
}

void silenceNote(int escNumber) {
  escs[escNumber]->sendRaw11Bit(COMMAND_REST);

  motorState[escNumber].noteActive = false;
  motorState[escNumber].currentNote = -1;
}


// Song controls

void skipSong() {
  // silence current note
  for (int i = 0; i < ESC_COUNT; ++i) {
    silenceNote(i);
  }

  if (song) {
    song.close();
  }

  ++songNumber;

  if (!openSong(songNumber)) {
    Serial.println("Reached final numbered song. Returning to song1.");

    songNumber = 1;

    if (!openSong(songNumber)) {
      Serial.println("song1.txt not found.");
      playerState = PlayerState::STOPPED;
    }
  }
}

void replaySong() {
  for (int i = 0; i < ESC_COUNT; ++i) {
    silenceNote(i);
  }

  if (!openSong(songNumber)) {
    Serial.println("Could not replay current song.");
    playerState = PlayerState::STOPPED;
  }
}


// Pause/resume controls

void pausePlayback() {
  if (playerState != PlayerState::PLAYING) {
    return;
  }

  uint32_t now = millis();

  if (motorState[0].noteActive && !timeReached(now, eventEndMs)) {
    pausedRemainingMs = eventEndMs - now;
  } else {
    pausedRemainingMs = 0;
  }

  for (int i = 0; i < ESC_COUNT; i++) {
    escs[i]->sendRaw11Bit(COMMAND_REST);
  }

  playerState = PlayerState::PAUSED;

  Serial.println("Playback paused.");
}

void resumePlayback() {
  if (playerState != PlayerState::PAUSED) {
    return;
  }

  uint32_t now = millis();

  playerState = PlayerState::PLAYING;

  if (motorState[0].noteActive && pausedRemainingMs > 0) {
    eventEndMs = now + pausedRemainingMs;
    nextRefreshMs = now + NOTE_REFRESH_MS;
    for (int i = 0; i < ESC_COUNT; i++) {
      if (motorState[i].currentNote >= 0) escs[i]->sendRaw11Bit(motorState[i].currentNote);
    }
  } else {
    for (int i = 0; i < ESC_COUNT; i++) {
      motorState[i].noteActive = false;
    }
  }
  
  Serial.println("Playback resumed.");
}

void stopPlayback() {
  if (song) {
    song.close();
  }
  
  for (int i = 0; i < ESC_COUNT; i++) {
    escs[i]->sendRaw11Bit(COMMAND_REST);
  }

  playerState = PlayerState::STOPPED;
  
  for (int i = 0; i < ESC_COUNT; i++) {
    motorState[i].noteActive = false;
    motorState[i].currentNote = -1;
  }
  tempoBpm = -1;
  pausedRemainingMs = 0;
}


// Note conversion

int noteToPianoKey(const String& note) {
  /*
    Rest command

    A rest line should look like:
        R 1/4
  */

  if (note == "R--") {
    return COMMAND_REST;
  }

  /*
    Ordinary notes must look like:
        C*4
        F#4
        Bb3
        G^5
        A$2
  */

  if (note.length() != 3) {
    return -1;
  }

  char letter = note[0];
  char accidental = note[1];
  char octaveCharacter = note[2];

  int naturalOffset;

  switch (letter) {
    case 'C':
      naturalOffset = 0;
      break;

    case 'D':
      naturalOffset = 2;
      break;

    case 'E':
      naturalOffset = 4;
      break;

    case 'F':
      naturalOffset = 5;
      break;

    case 'G':
      naturalOffset = 7;
      break;

    case 'A':
      naturalOffset = 9;
      break;

    case 'B':
      naturalOffset = 11;
      break;

    default:
      return -1;
  }

  int accidentalOffset;

  switch (accidental) {
    case '$':
      accidentalOffset = -2;
      break;

    case 'b':
      accidentalOffset = -1;
      break;

    case '*':
      accidentalOffset = 0;
      break;

    case '#':
      accidentalOffset = 1;
      break;

    case '^':
      accidentalOffset = 2;
      break;

    default:
      return -1;
  }

  if (octaveCharacter < '0' || octaveCharacter > '8') {
    return -1;
  }

  int octave = octaveCharacter - '0';

  int absoluteSemitone =
    octave * 12 +
    naturalOffset +
    accidentalOffset;

  
  // A0 is the first piano key. index 9

  int pianoKey = absoluteSemitone - 9;

  if (pianoKey < 0 || pianoKey > 87) {
    return -1;
  }

  return pianoKey;
}


// Timing helper

bool timeReached(uint32_t currentTime, uint32_t targetTime) {
  return static_cast<int32_t>(currentTime - targetTime) >= 0;
}

// obvious enough
int countCharacter(const String& text, char target) {
  int count = 0;

  for (char c : text) {
    if (c == target) {
      ++count;
    }
  }

  return count;
}
