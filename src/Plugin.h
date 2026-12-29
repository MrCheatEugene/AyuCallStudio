#pragma once
#include "Audio.h"

namespace Studio {
bool Ready();
int VoiceIndex();
void SetVoice(int mode);
int Volume();
void SetVolume(int volume);
void Choose(int slot);
void Play(int slot);
void Stop();
}
