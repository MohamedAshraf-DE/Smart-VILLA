#pragma once
// Phase 5: subtle audio feedback for interactions (Windows waveOut, no extra library).
//
// A mixer thread fills four 23 ms buffers of 44.1 kHz stereo. Short effects are
// synthesised once at start-up (no sound files): door latch + swing, slider roll, switch
// click, gate motor, car door. Two continuous voices are synthesised live from
// parameters the game sets every frame: the V8 engine (firing frequency = rpm / 60 * 4,
// a few harmonics with load-dependent brightness and combustion noise) and running water
// (shower / taps: filtered noise). Automated runs (capture, benchmark, record) never
// initialise it, so play() is then a no-op.
#include <string>

namespace sv::audio {

struct EngineControl;

// Phase 8.4: Impact (body hitting a barrier / tree: thump + metal clang), Scrape (a short burst
// of metal grinding, repeated while sliding along a rail), Nitro (whoosh), Pop (exhaust backfire)
enum class Sfx { Click, DoorOpen, DoorClose, SlideOpen, SlideClose, GateMotor, CarDoor, EngineStart, Beep, Impact, Scrape, Nitro, Pop, Count };

bool init();
void shutdown();
bool active();
void play(Sfx s, float gain = 1.0f);
// rpm in revolutions per minute (idle ~ 800), load 0..1 (throttle), speed in m/s (road and
// wind noise); on = false fades out. Phase 6: played from the sampled AMG V8 layers
// (EngineSound) when assets/audio holds them, else synthesised as before.
void setEngine(bool on, float rpm, float load, float speed = 0.0f);
// Phase 6 hotfix: the full vehicle telemetry for the granular engine and the tyres (gear,
// interior / exterior camera, slip, surface, ground contact); see EngineSound.h
void setVehicle(const EngineControl& c);
// 0 = silent .. 1 = shower close by
void setWater(float gain);

// Phase 7: music from the user's local Music folder (decoded at run time, never copied).
// Keys 1-4 in the car = tracks 0-3; every (re)start seeks to the track's start time.
int musicTrackCount();
std::string musicTrackTitle(int track);
void radioSet(bool on);                                  // the bedroom radio (John Denver from 1:42); off = pause
bool radioOn();
void radioPlace(float gain, float pan, float muffle);    // per frame: distance gain, pan -1..1, occlusion 0..1
void carMusicSelect(int track);                          // cross-fades to the track at its start time
void carMusicToggle();                                   // play / pause (position kept)
void carMusicPause(bool paused);
bool carMusicPlaying();
int carMusicTrack();
double carMusicPosition();
void carMusicListener(float present, float cabin);       // in the car 0..1, driver's seat view 0..1
// Phase 7: rain sound: intensity 0..1, indoor 0..1 (under a roof: muffled), inCar 0..1 (roof patter)
void setRain(float intensity, float indoor, float inCar);
void update();                                           // per frame (track ends)

} // namespace sv::audio
