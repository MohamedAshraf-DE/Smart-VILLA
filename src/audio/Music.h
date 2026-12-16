#pragma once
// Phase 7: music playback from the user's local Music folder (never copied, converted or
// redistributed: the files are decoded at run time with Windows Media Foundation).
//
// Three decks share one decoder thread: two for the car (a new track cross-fades in while
// the old one fades out) and one for the bedroom radio. Each deck decodes ahead into a
// 2 s ring buffer; the mixer thread only copies from it. Every start or restart seeks to
// the track's configured start time (John Denver 1:42, ABD 1:27, others 0:00); pausing
// keeps the position. Internal to the audio module (see Audio.h for the public calls).
#include <string>

namespace sv::audio::music {

// scans *.mp3 / *.m4a / *.wma / *.wav, starts the decoder thread; narration: an optional extra
// recording (Phase 9.1, the Silent Hill arrival) kept apart from the numbered tracks
bool init(const std::string& folder, const std::wstring& narration = {}, double narrationStart = 0.0);
void shutdown();
int trackCount();
std::string title(int track);

// mixer thread: adds the radio and the car music into acc (interleaved stereo, frames),
// returns the car music's level at the listener (0..1) for ducking the vehicle sounds
float mix(float* acc, int frames);

// control (main thread)
void radioSet(bool on);
bool radioOn();
void radioPlace(float gain, float pan, float muffle);   // distance gain 0..1, pan -1..1, occlusion 0..1
void carSelect(int track);       // start (or restart) a track at its start time, cross-faded
void carToggle();                // play / pause, position kept
void carPause(bool paused, float fadeSeconds = 0.0f);   // 0 = the default quick fade
bool carPlaying();
int carTrack();
double carPosition();            // seconds into the track
void carListener(float present, float cabin);   // present: in the car; cabin: driver's seat view
// Phase 9.1: the narration. Cue decodes ahead from its exact start frame, play begins with the
// very next mixed block, stop fades it out; the original audio is only scaled, never processed.
bool narrationAvailable();
void narrationCue();
void narrationPlay();
void narrationStop(float fadeSeconds);
bool narrationPlaying();
double narrationTime();          // seconds of it heard since the start point
float narrationLevel();          // fade level 0..1
void waitDecoded(int frames);    // offline mixing only: blocks until the sounding decks have frames ready
void update();                   // track ends: radio loops, car advances

} // namespace sv::audio::music
