// winhost/media.h - sound, music and movies, as the original did them through MCI (Media_OpenAndPlay 1008:5cfe:
// "waveaudio" for .wav, "sequencer" for .mid, one of each at a time; movies through "mciaap.drv", replaced here by
// opgfx::FlcPlayer). Settings come from OUTPOST.INI [general] music= / sound= / movies= like the original. Every MCI call runs on an
// audio thread (media.cpp), so a slow audio device can never stop the game window from answering.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include "opgfx/reslib.h"

namespace media {

void init(HWND notifyWindow, opgfx::ResLib* lib, const std::string& iniPath);
bool soundOn(); bool musicOn(); bool moviesOn();
void setSound(bool on); void setMusic(bool on); void setMovies(bool on);   // also written back to OUTPOST.INI

// FUN_1008_5c5c: an asset-table sound (kImages kind 3); names without an extension get .wav, else .mid.
bool playAsset(int assetIndex);
// FUN_1008_5c7c / FUN_1010_85be: an announcement from the voice table (fem*.wav / add*.wav).
bool playVoice(int voiceIndex);
bool playFile(const std::string& name);    // a file name looked up on the opimage= search path
void stopAll();
// (kept for the window procedures: MCI notifications now go to the audio thread, so this never handles a message)
bool handleMessage(UINT msg, WPARAM wp, LPARAM lp);

// A modal movie screen (C_1018_6c66 vslot13, 1018:6adc): black 640x480 area, movie centred, its sound started
// with it; any key or click ends it. Returns false when the movie could not be played (or movies are off).
bool playMovie(HWND owner, int assetIndex, int soundAsset = 0);
// A chain of videos (the launch sequences, the news movies): the black movie window stays up between them (the original's movie
// screen window FUN_1008_2c4e lives until the chain's last video has played), so the game does not flicker through.
void beginMovieOverlay(HWND owner);
void endMovieOverlay();
const opgfx::MovieScreen* movieScreen(int windowId);

} // namespace media
