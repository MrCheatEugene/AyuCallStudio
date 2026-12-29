#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace Studio {

constexpr int Rate = 48000;
constexpr int Block = 480;
constexpr int SlotCount = 4;
enum class Voice { Off, Radio, Robot, Deep, High };

std::vector<int16_t> ReadWave(const std::filesystem::path &path);
int16_t ClampSample(float sample);

class VoiceEffect {
public:
	void Reset();
	void Process(int16_t *pcm, int frames, int channels, Voice voice);

private:
	static constexpr int Window = 1440;
	static constexpr int RingSize = 2048;
	std::array<std::array<float, RingSize>, 2> _ring = {};
	std::array<float, 2> _low = {};
	std::array<float, 2> _high = {};
	size_t _index = 0;
	size_t _history = 0;
	float _phase = 0;
	float _carrier = 0;
	Voice _voice = Voice::Off;
	int _channels = 0;
};

}
