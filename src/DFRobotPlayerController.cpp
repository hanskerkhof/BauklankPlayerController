#include <Arduino.h>
#include "DFRobotPlayerController.h"
#include "DebugLevelManager.h"
#include "DFRobotDFPlayerMini.h"

#if defined(ESP32)
    DFRobotPlayerController::DFRobotPlayerController(int rxPin, int txPin, int uart)
        : serialRxPin(rxPin), serialTxPin(txPin), mySoftwareSerial(rxPin, txPin) {
        (void)uart;
    }
#else
    DFRobotPlayerController::DFRobotPlayerController(int rxPin, int txPin)
        : serialRxPin(rxPin), serialTxPin(txPin), mySoftwareSerial(rxPin, txPin) {
    }
#endif

void DFRobotPlayerController::beginFastTxOnly() {
  PlayerController::begin();

  Serial.println(F("Initializing DFPlayer TX-only fast path ..."));
  Serial.printf("[DFPlayer] serial wiring rx=%d tx=%d\n", serialRxPin, serialTxPin);
  PlayerInitResult initResult{};
  initResult.rxPin = (int8_t)serialRxPin;
  initResult.txPin = (int8_t)serialTxPin;
  initResult.attemptedAck = false;
  initResult.finalUsedAck = false;
  initResult.fallbackFromAckToNoAck = false;
  initResult.finalProfile = DfInitProfile::NoAckNoReset;

#if defined(ESP32)
  if (serialRxPin >= 0) {
    Serial.println(F("[DFPlayer] beginFastTxOnly requested with RX enabled, falling back to normal begin()"));
    begin();
    return;
  }

  mySoftwareSerial.begin(9600, SWSERIAL_8N1, serialRxPin, serialTxPin, false);
  if (!mySoftwareSerial) {
    Serial.printf("[DFPlayer] invalid software serial pin configuration rx=%d tx=%d\n", serialRxPin, serialTxPin);
    initResult.success = false;
    emitInitResult(initResult);
    return;
  }

  Serial.println(F("[DFPlayer] fast profile=NOACK+NORESET"));
  if (!myDFPlayer.begin(mySoftwareSerial, /*isAck=*/false, /*doReset=*/false)) {
    Serial.println(F("[DFPlayer] fast init failed, falling back to normal begin()"));
    begin();
    return;
  }
#else
  initResult.success = false;
  initResult.finalProfile = DfInitProfile::Unknown;
  emitInitResult(initResult);
  begin();
  return;
#endif

  Serial.println(F("DFPlayer Mini online (fast TX-only)."));
  delay(20);
  myDFPlayer.outputDevice(DFPLAYER_DEVICE_SD);
  delay(DF_CMD_GAP_MS);
  initResult.success = true;
  emitInitResult(initResult);
}


void DFRobotPlayerController::begin() {
  PlayerController::begin();

  Serial.println(F("Initializing DFPlayer ... (May take 3~5 seconds)"));
  Serial.printf("[DFPlayer] serial wiring rx=%d tx=%d\n", serialRxPin, serialTxPin);

  // DFPlayer cold-boot grace time (first power-up can be slow)
  //  - 300–800 ms is often enough; 1500–2500 ms is safest with some cards.
  //  delay(1500);

  bool ok = false;
  uint8_t totalAttempt = 0;
  PlayerInitResult initResult{};
  initResult.rxPin = (int8_t)serialRxPin;
  initResult.txPin = (int8_t)serialTxPin;
  initResult.finalProfile = DfInitProfile::Unknown;

#if defined(ESP32)
  struct BeginProfile {
    bool isAck;
    bool doReset;
    uint8_t attempts;
    const char* label;
  };

  const bool hasRx = serialRxPin >= 0;
  if (!hasRx) {
    Serial.println(F("[DFPlayer] RX disabled, using TX-only software serial path"));
  }

  const BeginProfile bidirectionalProfiles[] = {
    { true,  true,  2, "ACK+RESET"     },
    { false, true,  2, "NOACK+RESET"   },
    { false, false, 2, "NOACK+NORESET" },
  };
  const BeginProfile txOnlyProfiles[] = {
    { false, true,  2, "NOACK+RESET"   },
    { false, false, 2, "NOACK+NORESET" },
  };

  const bool useAckProfiles = hasRx && !skipAckInit;
  if (hasRx && skipAckInit) {
    Serial.println(F("[DFPlayer] ACK init skipped, starting at NOACK+RESET"));
  }
  const BeginProfile* beginProfiles = useAckProfiles ? bidirectionalProfiles : txOnlyProfiles;
  const size_t beginProfileCount = useAckProfiles
    ? (sizeof(bidirectionalProfiles) / sizeof(bidirectionalProfiles[0]))
    : (sizeof(txOnlyProfiles) / sizeof(txOnlyProfiles[0]));
  const BeginProfile* successfulProfile = nullptr;

  for (size_t profileIndex = 0; profileIndex < beginProfileCount; ++profileIndex) {
    const BeginProfile& profile = beginProfiles[profileIndex];
    if (profile.isAck) {
      initResult.attemptedAck = true;
    }
    Serial.printf(
      "[DFPlayer] begin profile=%s isAck=%s doReset=%s\n",
      profile.label,
      profile.isAck ? "true" : "false",
      profile.doReset ? "true" : "false"
    );

    for (uint8_t attempt = 0; attempt < profile.attempts && !ok; ++attempt) {
      totalAttempt++;
      mySoftwareSerial.begin(9600, SWSERIAL_8N1, serialRxPin, serialTxPin, false);
      if (!mySoftwareSerial) {
        Serial.printf("[DFPlayer] invalid software serial pin configuration rx=%d tx=%d\n", serialRxPin, serialTxPin);
        initResult.success = false;
        initResult.finalProfile = DfInitProfile::Unknown;
        emitInitResult(initResult);
        return;
      }
      ok = myDFPlayer.begin(mySoftwareSerial, profile.isAck, profile.doReset);

      if (!ok) {
        Serial.printf(
          "[DFPlayer] begin failed profile=%s attempt=%u totalAttempt=%u\n",
          profile.label,
          attempt + 1,
          totalAttempt
        );
        for (uint16_t i = 0; i < 50; ++i) { delay(10); }
      }
    }

    if (ok) {
      successfulProfile = &profile;
      Serial.printf("[DFPlayer] begin succeeded with profile=%s\n", profile.label);
      break;
    }
  }

  if (successfulProfile) {
    if (successfulProfile->isAck && successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::AckReset;
    } else if (!successfulProfile->isAck && successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::NoAckReset;
    } else if (!successfulProfile->isAck && !successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::NoAckNoReset;
    }
    initResult.finalUsedAck = successfulProfile->isAck;
  }
#else
  struct BeginProfile {
    bool isAck;
    bool doReset;
    uint8_t attempts;
    const char* label;
  };

  const bool hasRx = serialRxPin >= 0;
  if (!hasRx) {
    Serial.println(F("[DFPlayer] RX disabled, using TX-only software serial path"));
  }

  const BeginProfile bidirectionalProfiles[] = {
    { true,  true,  2, "ACK+RESET"     },
    { false, true,  2, "NOACK+RESET"   },
    { false, false, 2, "NOACK+NORESET" },
  };
  const BeginProfile txOnlyProfiles[] = {
    { false, true,  2, "NOACK+RESET"   },
    { false, false, 2, "NOACK+NORESET" },
  };

  const bool useAckProfiles = hasRx && !skipAckInit;
  if (hasRx && skipAckInit) {
    Serial.println(F("[DFPlayer] ACK init skipped, starting at NOACK+RESET"));
  }
  const BeginProfile* beginProfiles = useAckProfiles ? bidirectionalProfiles : txOnlyProfiles;
  const size_t beginProfileCount = useAckProfiles
    ? (sizeof(bidirectionalProfiles) / sizeof(bidirectionalProfiles[0]))
    : (sizeof(txOnlyProfiles) / sizeof(txOnlyProfiles[0]));
  const BeginProfile* successfulProfile = nullptr;

  for (size_t profileIndex = 0; profileIndex < beginProfileCount; ++profileIndex) {
    const BeginProfile& profile = beginProfiles[profileIndex];
    if (profile.isAck) {
      initResult.attemptedAck = true;
    }
    Serial.printf(
      "[DFPlayer] begin profile=%s isAck=%s doReset=%s\n",
      profile.label,
      profile.isAck ? "true" : "false",
      profile.doReset ? "true" : "false"
    );

    for (uint8_t attempt = 0; attempt < profile.attempts && !ok; ++attempt) {
      totalAttempt++;
      mySoftwareSerial.begin(9600);
      ok = myDFPlayer.begin(mySoftwareSerial, profile.isAck, profile.doReset);

      if (!ok) {
        Serial.printf(
          "[DFPlayer] begin failed profile=%s attempt=%u totalAttempt=%u\n",
          profile.label,
          attempt + 1,
          totalAttempt
        );
        for (uint16_t i = 0; i < 50; ++i) { delay(10); }
      }
    }

    if (ok) {
      successfulProfile = &profile;
      Serial.printf("[DFPlayer] begin succeeded with profile=%s\n", profile.label);
      break;
    }
  }

  if (successfulProfile) {
    if (successfulProfile->isAck && successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::AckReset;
    } else if (!successfulProfile->isAck && successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::NoAckReset;
    } else if (!successfulProfile->isAck && !successfulProfile->doReset) {
      initResult.finalProfile = DfInitProfile::NoAckNoReset;
    }
    initResult.finalUsedAck = successfulProfile->isAck;
  }
#endif

  if (!ok) {
    Serial.println(F("Unable to begin after retries:"));
    Serial.println(F("1. Recheck RX/TX wiring (DF TX -> MCU RX, DF RX -> MCU TX)."));
    Serial.println(F("2. Ensure SD card is inserted and files are valid."));
    initResult.success = false;
    initResult.fallbackFromAckToNoAck = false;
    emitInitResult(initResult);
    // Don’t hard-spin: just return and let the rest of the app keep running.
    return;
  }

  // The internal processing takes 30–120 ms depending on the command.
  //
  // Typical command processing times:
  //
  // Command	                            Safe spacing
  // volume(), pause(), resume()	        40–80 ms
  // next(), previous()	                  70–150 ms
  // play(track) (especially in folders)	120–250 ms (SD lookup delay)
  //
  // Transmission time at 9600 baud: ~10 ms per command.
  // Processing time inside DFPlayer: 50–200 ms depending on command.
  //
  // Use:
  //  delay(120 ms) between normal commands
  //  delay(200–300 ms) after play()

  Serial.println(F("DFPlayer Mini online."));

  // Let the DFPlayer settle after reset/mount
  delay(100);
  myDFPlayer.stop();
  delay(DF_CMD_GAP_MS);
  // (optional but often helpful)
  myDFPlayer.outputDevice(DFPLAYER_DEVICE_SD);
  delay(DF_CMD_GAP_MS);
  myDFPlayer.setTimeOut(1000);
  delay(DF_CMD_GAP_MS);

  initResult.success = true;
  initResult.fallbackFromAckToNoAck = initResult.attemptedAck && !initResult.finalUsedAck;
  emitInitResult(initResult);
}

void DFRobotPlayerController::playTrack(int track, unsigned long durationMs, const char* trackName) {
    int _folder = ((track - 1) / 255) + 1;
    int _track = ((track - 1) % 255) + 1;

    // DEBUG_PRINT(DebugLevel::COMMANDS | DebugLevel::PLAYBACK,
    //            "  ▶️ %s - track: %u (Dec) '%s', duration: %lu ms",
    //             __PRETTY_FUNCTION__, track, trackName, durationMs);

    Serial.printf("  ▶️ %s - track: %u (Dec) '%s', duration: %lu ms\n", "DFRobotPlayerController::playTrack", track, trackName, durationMs);

    // myDFPlayer.playFolder(_folder, _track);
    executePlayerCommandNowBase(DFCmd_PlayTrack, (uint16_t)track);
    // Call the base class for status, duration and trackName
    PlayerController::playSoundSetStatus(track, durationMs, trackName);
}

void DFRobotPlayerController::playSound(int track, unsigned long durationMs, const char* trackName) {
  Serial.printf("  !! Warning: DYPlayerController::playSound will be deprecated in v3. Use playTrack instead.\n");
  playTrack(track, durationMs, trackName);
}

void DFRobotPlayerController::stop() {
    Serial.printf("  ⏹️ %s - Stopping sound\n", __PRETTY_FUNCTION__);
    Serial.printf("      %s - myDFPlayer.stop()\n", __PRETTY_FUNCTION__);

    executePlayerCommandNowBase(DFCmd_Stop);
    // myDFPlayer.stop();

    // Call base class for status
    PlayerController::stopSoundSetStatus();
}

void DFRobotPlayerController::setPlayerVolume(uint8_t v) {
  if (v == lastSetPlayerVolume) return;
  executePlayerCommandNowBase(DFCmd_Volume, v);
//    if (_playerVolume != lastSetPlayerVolume) {
//      executePlayerCommandBase(DFCmd_Volume, _playerVolume);
//        // myDFPlayer.volume(_playerVolume);
//        lastSetPlayerVolume = _playerVolume;
////        Serial.printf("%s - Set DF Player volume to %d\n", __PRETTY_FUNCTION__, _playerVolume);
////    } else {
////        Serial.printf("%s - Volume already set to %d\n", __PRETTY_FUNCTION__, _playerVolume);
//    }
    // delay(DF_CMD_GAP_MS);
}

void DFRobotPlayerController::enableLoop()  { executePlayerCommandBase(DFCmd_LoopOn);  isLooping = true;  }
void DFRobotPlayerController::disableLoop() { executePlayerCommandBase(DFCmd_LoopOff); isLooping = false; }

//void DFRobotPlayerController::enableLoop() {
//    delay(DF_CMD_GAP_MS);
//}
//
//void DFRobotPlayerController::disableLoop() {
//    delay(DF_CMD_GAP_MS);
//}

void DFRobotPlayerController::setEqualizerPreset(EqualizerPreset preset) {
  uint8_t eq = DFPLAYER_EQ_NORMAL;
  switch (preset) {
    case EqualizerPreset::POP:     eq = DFPLAYER_EQ_POP;     break;
    case EqualizerPreset::ROCK:    eq = DFPLAYER_EQ_ROCK;    break;
    case EqualizerPreset::JAZZ:    eq = DFPLAYER_EQ_JAZZ;    break;
    case EqualizerPreset::CLASSIC: eq = DFPLAYER_EQ_CLASSIC; break;
    case EqualizerPreset::BASS:    eq = DFPLAYER_EQ_BASS;    break;
    default:                       eq = DFPLAYER_EQ_NORMAL;  break;
  }
  executePlayerCommandNowBase(DFCmd_Eq, eq);
  PlayerController::setEqualizerPreset(preset);
}

//void DFRobotPlayerController::setEqualizerPreset(EqualizerPreset preset) {
//    switch(preset) {
//        case EqualizerPreset::NORMAL:
//            myDFPlayer.EQ(DFPLAYER_EQ_NORMAL);
//            break;
//        case EqualizerPreset::POP:
//            myDFPlayer.EQ(DFPLAYER_EQ_POP);
//            break;
//        case EqualizerPreset::ROCK:
//            myDFPlayer.EQ(DFPLAYER_EQ_ROCK);
//            break;
//        case EqualizerPreset::JAZZ:
//            myDFPlayer.EQ(DFPLAYER_EQ_JAZZ);
//            break;
//        case EqualizerPreset::CLASSIC:
//            myDFPlayer.EQ(DFPLAYER_EQ_CLASSIC);
//            break;
//        case EqualizerPreset::BASS:
//            myDFPlayer.EQ(DFPLAYER_EQ_BASS);
//            break;
//    }
//    delay(DF_CMD_GAP_MS);
//    // call base class for status
//    PlayerController::setEqualizerPreset(preset);
//}

void DFRobotPlayerController::sendCommand(uint8_t type, uint16_t a, uint16_t b) {
  // Wire-level: log what we are about to tell the DF library to do.
  Serial.print(F("[WIRE:DF] "));
  switch (type) {
    case DFCmd_PlayTrack: Serial.print(F("play(")); Serial.print(a); Serial.println(')'); myDFPlayer.play(a); break;
    case DFCmd_Stop:      Serial.println(F("stop()"));                                   myDFPlayer.stop();    break;
    case DFCmd_LoopOn:    Serial.println(F("loop(true)"));                                myDFPlayer.loop(true);  break;
    case DFCmd_LoopOff:   Serial.println(F("loop(false)"));                               myDFPlayer.loop(false); break;
    case DFCmd_Volume:
      Serial.print(F("volume(")); Serial.print((uint8_t)a); Serial.println(')');
      myDFPlayer.volume((uint8_t)a);
      lastSetPlayerVolume = (int8_t)constrain((int)a, (int)MIN_VOLUME, (int)MAX_VOLUME);
      break;
    case DFCmd_Eq:        Serial.print(F("EQ(")); Serial.print((uint8_t)a); Serial.println(')');     myDFPlayer.EQ((uint8_t)a);     break;
    default:              Serial.println(F("UNKNOWN")); break;
  }
}

void DFRobotPlayerController::update() {
    PlayerController::update(); // Call the base class update method
}
