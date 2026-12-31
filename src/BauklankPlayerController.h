// BauklankPlayerController.h
#pragma once
#include <Arduino.h>

#if defined(NO_PLAYER_ENABLED)
// Provide only the bare minimum of PlayerController so NOPlayerController can inherit

//class PlayerController {
//public:
//  virtual const char* getPlayerTypeName() const { return "NoPlayerBase"; }
//  virtual void begin() {}
//  virtual void setVolume(int) {}
//  virtual void playSound(int, unsigned long, const char*) {}
//  virtual void playTrack(int, unsigned long, const char*) {}
//  virtual void stop() {}
//  virtual void enableLoop() {}
//  virtual void disableLoop() {}
//  // and tiny stubs for types/enums you use:
//  enum class EqualizerPreset : uint8_t { NORMAL = 0 };
//  void update() {}
//};

#else


#if __has_include("debug.h")
    #include "debug.h"
#endif

#ifndef DISPLAY_PLAYER_STATUS_ENABLED
// Display player status on a player state change.
#define DISPLAY_PLAYER_STATUS_ENABLED false
#endif

#ifndef DISPLAY_PLAYER_STATUS_PERIODIC
// Display player status every 5 seconds.
#define DISPLAY_PLAYER_STATUS_PERIODIC false
#endif

#include <stdint.h>

enum class DfInitProfile : uint8_t {
  Unknown = 0,
  AckReset,
  NoAckReset,
  NoAckNoReset
};

struct PlayerInitResult {
  bool success = false;
  bool attemptedAck = false;
  bool finalUsedAck = false;
  bool fallbackFromAckToNoAck = false;
  int8_t rxPin = -1;
  int8_t txPin = -1;
  DfInitProfile finalProfile = DfInitProfile::Unknown;
};

using InitResultCallback = void (*)(const PlayerInitResult&, void* userCtx);

class PlayerController {
public:
  bool debug = false;

  static const uint8_t MIN_VOLUME = 0;
  static const uint8_t MAX_VOLUME = 30;
  // static const int DEFAULT_VOLUME = 15;
  static const int MIN_FADE_DURATION_MS = 1400;

  enum PlayerStatus {
      STATUS_STOPPED,
      STATUS_PLAYING
  };

  enum class FadeDirection {
      NONE,
      IN,
      OUT
  };

//| const             | value  |
//| :---------------- | :----- |
//| `DY::Eq::Normal`  | `0x00` |
//| `DY::Eq::Pop`     | `0x01` |
//| `DY::Eq::Rock`    | `0x02` |
//| `DY::Eq::Jazz`    | `0x03` |
//| `DY::Eq::Classic` | `0x04` |

// DFRobotDFPlayerMini.h
//#define DFPLAYER_EQ_NORMAL 0
//#define DFPLAYER_EQ_POP 1
//#define DFPLAYER_EQ_ROCK 2
//#define DFPLAYER_EQ_JAZZ 3
//#define DFPLAYER_EQ_CLASSIC 4
//#define DFPLAYER_EQ_BASS 5

// DY player
//typedef enum class Eq : byte
//  {
//    Normal,
//    Pop,
//    Rock,
//    Jazz,
//    Classic
//  } eq_t;

// EQ_NORMAL
// EQ_POP
// EQ_ROCK
// EQ_JAZZ
// EQ_CLASSIC
// EQ_BASS

  enum class EqualizerPreset : uint8_t {
      NORMAL = 0,
      POP = 1,
      ROCK = 2,
      JAZZ = 3,
      CLASSIC = 4,
      BASS = 5
  };

  // Simple debug setter
  void setDebug(bool enabled) {
      debug = enabled;
  }

  void setInitResultCallback(InitResultCallback cb, void* userCtx) {
    initResultCallback = cb;
    initResultCallbackCtx = userCtx;
  }

  bool hasLastInitResult() const { return hasInitResult; }
  const PlayerInitResult& getLastInitResult() const { return lastInitResult; }

  // Helpers
  const char* playerStatusToString(PlayerStatus status) {
      switch (status) {
          case STATUS_STOPPED: return "STATUS_STOPPED";
          case STATUS_PLAYING: return "STATUS_PLAYING";
          default: return "UNKNOWN_STATUS";
      }
  }

  virtual const char* getPlayerTypeName() const { return "Unknown"; }

  virtual void begin() = 0;
  virtual void setVolume(int volume);
  int getVolume();

  // Mute keeps the hardware at 0 while setVolume(), fades and the volume knob keep
  // updating the remembered volume, which comes back on unmute. Not persisted.
  void setMuted(bool muted);
  bool isMuted() const { return isOutputMuted; }
  // Sends the volume that applies now once more, in case the player module missed it.
  void resendVolume();

  virtual void fadeIn(int durationMs, int targetVolume, int playTrack, unsigned long trackDurationMs, const char* trackName);
  virtual void fadeOut(int durationMs, int targetVolume, bool stopSound);
  virtual void fadeTo(int durationMs,int targetVolume);
  void stopFade(bool stopSound = false);
  bool isFading();
  bool isFadingIn();
  bool isFadingOut();

  virtual void playSound(int track, unsigned long durationMs, const char* trackName);
  virtual void playTrack(int track, unsigned long durationMs, const char* trackName);

  // Deferred/scheduled play (generic syncPlaySound support). countdownMs is
  // measured from the call. volume < 0 => leave current volume unchanged. The
  // resolved durationMs/trackName are supplied by the caller (sketch resolves
  // them via SoundLibrary); trackName must point to static/flash storage.
  // Fires from update(); cancelled by any stop()/stopSound (stopSoundSetStatus).
  void schedulePlay(int track, unsigned long durationMs, const char* trackName,
                    int volume, uint32_t countdownMs);
  void cancelScheduledPlay();
  bool hasScheduledPlay() const { return _syncPlayPending; }

  virtual void playSoundSetStatus(int track, unsigned long durationMs, const char* trackName);
  virtual void stopSoundSetStatus();
  virtual void stop();

  virtual void enableLoop() = 0;
  virtual void disableLoop() = 0;

  virtual void setEqualizerPreset(EqualizerPreset preset) = 0;
  static const char* equalizerPresetToString(EqualizerPreset preset);

  void displayPlayerStatusBox();
  void displayVolumeProgressBar();
  void displayEqualizerSettings();

  //    void playSoundRandom(int minTrack, int maxTrack);
  void update();
  bool isSoundPlaying() const { return playerStatus == STATUS_PLAYING; }
  int getCurrentTrack() const { return currentTrack; }
  // Returns elapsed playback time in ms (0 when not playing); capped at duration.
  unsigned long getPlayElapsedMs() const {
    if (playerStatus != STATUS_PLAYING || playStartTime == 0) return 0;
    unsigned long elapsed = millis() - playStartTime;
    return (playDuration > 0 && elapsed > playDuration) ? playDuration : elapsed;
  }
  // Returns total track duration in ms as reported by the sound library (0 if unknown).
  unsigned long getPlayDurationMs() const { return playDuration; }
  const char* createProgressBar(int value, int maxLength);

  inline void executePlayerCommandBase(uint8_t type, uint16_t a = 0, uint16_t b = 0) {
    // last-wins pending slot
    _pendingType = type;
    _pendingA    = a;
    _pendingB    = b;
    // No logging or flushing here (ISR-safe). Actual send happens in update().
  }

  void flushPendingIfReadyBase_();
  void executePlayerCommandNowBase(uint8_t type, uint16_t a = 0, uint16_t b = 0);

protected:
    bool isLooping = false;
//    int lastPlayedTrack = -1;  // Add this line

    virtual void setPlayerVolume(uint8_t playerVolume) = 0;
    // For controllers that skip an unchanged volume: forget what was sent, so the next one goes out.
    virtual void forgetSentVolume() {}

    PlayerStatus playerStatus;
//    PlayerStatus playerStatus = STATUS_STOPPED;  // Add this line
    unsigned long playStartTime = 0;
    unsigned long playDuration = 0;

    FadeDirection fadeDirection = FadeDirection::NONE;
    unsigned long lastFadeTime = 0;

    // Volume-related variables
    int currentVolume { 0 };
    bool isOutputMuted { false };
    int targetVolume;
    int volumeStep;

    void decodeFolderAndTrack(uint16_t trackNumber, uint8_t& folder, uint8_t& track);
    static const int DEFAULT_FADE_INTERVAL_MS = 80;
    int fadeIntervalMs = DEFAULT_FADE_INTERVAL_MS;
    bool shouldStopAfterFade = false;

    // Derived classes must provide these:
    virtual void sendCommand(uint8_t type, uint16_t a, uint16_t b) = 0;
    virtual bool     isPlayCommand(uint8_t type) const { return false; }
    virtual uint16_t normalGapMs()    const = 0;
    virtual uint16_t afterPlayGapMs() const { return normalGapMs(); }

    // Pretty name for debug (derived overrides)
    virtual const char* cmdName(uint8_t type) const { return "?"; }

    void emitInitResult(const PlayerInitResult& result) {
      lastInitResult = result;
      hasInitResult = true;
      if (initResultCallback) {
        initResultCallback(result, initResultCallbackCtx);
      }
    }

//    // Call this instead of sending immediately: last call wins
//    inline void executePlayerCommandBase(uint8_t type, uint16_t a = 0, uint16_t b = 0) {
//        _pendingCmd.type  = type;
//        _pendingCmd.a     = a;
//        _pendingCmd.b     = b;
//        _pendingCmd.valid = true;
//        // Optionally try an immediate flush if the gap already elapsed:
//        flushPendingIfReadyBase();
//    }
    // ^^^ v2

private:
  // debug throttle/coalesce
  uint8_t  _dbgLastType { 0 };
  uint16_t _dbgLastA    { 0 };
  uint32_t _dbgNextLogMs{ 0 };
  static constexpr uint16_t DBG_POST_EVERY_MS = 80;

  // pending slot (last-wins)
  uint8_t  _pendingType { 0 };
  uint16_t _pendingA    { 0 };
  uint16_t _pendingB    { 0 };

  // spacing
  uint32_t _nextReadyMs { 0 };

  // deferred/scheduled play slot (syncPlaySound) — resolved values stored here
  bool          _syncPlayPending  { false };
  int           _syncPlayTrack    { -1 };
  unsigned long _syncPlayDuration { 0 };
  const char*   _syncPlayName     { nullptr };  // static/flash pointer (SoundLibrary)
  int           _syncPlayVolume   { -1 };       // -1 => leave current volume
  uint32_t      _syncPlayFireAtMs { 0 };

  // debug helpers (declared; defined in .cpp)
  void debugPost_(uint8_t type, uint16_t a, uint16_t b, uint32_t now);
  void debugSend_(uint8_t type, uint16_t a, uint16_t b, uint32_t now, uint16_t gapApplied) const;


    const char* fadeDirectionToString(FadeDirection direction);
    unsigned long fadeStartTime;
    int currentTrack;
    const char* currentTrackName;

    EqualizerPreset currentEqualizerPreset = EqualizerPreset::NORMAL;
    int bassLevel = 50;  // Example default value
    int midLevel = 50;   // Example default value
    int trebleLevel = 50; // Example default value

    InitResultCallback initResultCallback = nullptr;
    void* initResultCallbackCtx = nullptr;
    PlayerInitResult lastInitResult{};
    bool hasInitResult = false;

    // --- v2
//    CmdEnvelope _pendingCmd{};
//    uint32_t    _lastSentMs{0};
//    uint32_t    _nextReadyMs{0};
    // ^^^ v2
};
#endif
