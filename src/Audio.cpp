#include "Audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace Studio {
namespace {

uint32_t ReadLe(const unsigned char *p, int count) {
	uint32_t value = 0;
	for (auto i = 0; i != count; ++i) {
		value |= uint32_t(p[i]) << (8 * i);
	}
	return value;
}

[[noreturn]] void InvalidWave() {
	throw std::runtime_error("Expected a PCM 16-bit mono or stereo WAV file");
}

}

std::vector<int16_t> ReadWave(const std::filesystem::path &path) {
	auto file = std::ifstream(path, std::ios::binary | std::ios::ate);
	const auto size = file.tellg();
	if (size < 44 || size > 64 * 1024 * 1024) {
		InvalidWave();
	}
	auto bytes = std::vector<unsigned char>(static_cast<size_t>(size));
	file.seekg(0);
	if (!file.read(reinterpret_cast<char*>(bytes.data()), size)
		|| std::memcmp(bytes.data(), "RIFF", 4)
		|| std::memcmp(bytes.data() + 8, "WAVE", 4)) {
		InvalidWave();
	}
	const auto end = size_t(ReadLe(bytes.data() + 4, 4)) + 8;
	if (end < 12 || end > bytes.size()) {
		InvalidWave();
	}
	const unsigned char *format = nullptr;
	const unsigned char *data = nullptr;
	size_t dataSize = 0;
	for (auto offset = size_t(12); offset + 8 <= end;) {
		const auto chunk = bytes.data() + offset;
		const auto length = size_t(ReadLe(chunk + 4, 4));
		offset += 8;
		if (length + (length & 1) > end - offset) {
			InvalidWave();
		}
		if (!format && length >= 16 && !std::memcmp(chunk, "fmt ", 4)) {
			format = bytes.data() + offset;
		} else if (!data && !std::memcmp(chunk, "data", 4)) {
			data = bytes.data() + offset;
			dataSize = length;
		}
		offset += length + (length & 1);
	}
	if (!format || !data || ReadLe(format, 2) != 1
		|| ReadLe(format + 14, 2) != 16) {
		InvalidWave();
	}
	const auto channels = ReadLe(format + 2, 2);
	const auto rate = ReadLe(format + 4, 4);
	const auto stride = channels * 2;
	if ((channels != 1 && channels != 2) || rate < 8000 || rate > 192000
		|| ReadLe(format + 12, 2) != stride || dataSize % stride != 0
		|| dataSize < stride || dataSize / stride > size_t(rate) * 120) {
		InvalidWave();
	}
	const auto count = dataSize / stride;
	const auto mono = [&](size_t index) {
		const auto frame = data + index * stride;
		const auto left = int16_t(ReadLe(frame, 2));
		return (channels == 1)
			? float(left)
			: 0.5f * (left + int16_t(ReadLe(frame + 2, 2)));
	};
	auto result = std::vector<int16_t>((count * Rate + rate - 1) / rate);
	for (auto i = size_t(0); i != result.size(); ++i) {
		const auto position = i * size_t(rate);
		const auto index = position / Rate;
		const auto blend = float(position % Rate) / Rate;
		result[i] = ClampSample(std::lerp(
			mono(index), mono(std::min(index + 1, count - 1)), blend));
	}
	return result;
}

int16_t ClampSample(float sample) {
	return int16_t(std::lround(std::clamp(sample, -32768.0f, 32767.0f)));
}

void VoiceEffect::Reset() {
	_index = 0;
	_history = 0;
	_phase = 0;
	_carrier = 0;
	_low = {};
	_high = {};
	_channels = 0;
	_voice = Voice::Off;
}

void VoiceEffect::Process(int16_t *pcm, int frames, int channels, Voice voice) {
	if (_channels != channels || _voice != voice) {
		Reset();
		_channels = channels;
		_voice = voice;
	}
	if (voice == Voice::Off) {
		return;
	}
	const auto pitch = voice == Voice::Deep || voice == Voice::High;
	const auto sweep = (voice == Voice::Deep ? .25f : -.25f) / Window;
	for (auto i = 0; i != frames; ++i) {
		const auto carrier = _carrier < .5f ? 1.0f : -1.0f;
		const auto second = _phase < .5f ? _phase + .5f : _phase - .5f;
		const auto weight = 1.0f - std::abs(2.0f * _phase - 1.0f);
		for (auto channel = 0; channel != channels; ++channel) {
			auto &sample = pcm[i * channels + channel];
			const auto input = float(sample);
			if (pitch) {
				auto &ring = _ring[channel];
				ring[_index] = input;
				if (_history >= size_t(Window + 4)) {
					const auto read = [&](float phase) {
						const auto delay = 2.0f + phase * Window;
						const auto lag = size_t(delay);
						return std::lerp(
							ring[(_index + RingSize - lag) % RingSize],
							ring[(_index + RingSize - lag - 1) % RingSize],
							delay - float(lag));
					};
					const auto fade = std::min(float(_history - Window - 4) / Block, 1.0f);
					sample = ClampSample(std::lerp(
						input, std::lerp(read(second), read(_phase), weight), fade));
				}
			} else if (voice == Voice::Radio) {
				_low[channel] += .04f * (input - _low[channel]);
				_high[channel] += .34f * (input - _low[channel] - _high[channel]);
				sample = ClampSample(1.7f * std::clamp(_high[channel], -13500.0f, 13500.0f));
			} else {
				sample = ClampSample(input * (.3f + .7f * carrier));
			}
		}
		if (pitch) {
			_index = (_index + 1) % RingSize;
			_history = std::min(_history + 1, size_t(RingSize));
			_phase += sweep;
			_phase -= std::floor(_phase);
		} else if (voice == Voice::Robot) {
			_carrier += 78.0f / Rate;
			_carrier -= std::floor(_carrier);
		}
	}
}

}
