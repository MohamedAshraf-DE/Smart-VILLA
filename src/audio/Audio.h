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
namespace sv::audio {

enum class Sfx { Click, DoorOpen, DoorClose, SlideOpen, SlideClose, GateMotor, CarDoor, EngineStart, Beep, Count };

bool init();
void shutdown();
bool active();
void play(Sfx s, float gain = 1.0f);
// rpm in revolutions per minute (idle ~ 800), load 0..1 (throttle); on = false fades out
void setEngine(bool on, float rpm, float load);
// 0 = silent .. 1 = shower close by
void setWater(float gain);

} // namespace sv::audio
