#include <timecode/generator.hpp>

#include <algorithm>
#include <array>
#include <iostream>

int main() {
  timecode::GeneratorConfig config;
  config.rate = timecode::FrameRate::from(timecode::RateId::Fps25);

  timecode::SynchronizedGenerator generator;
  generator.configure(config);
  generator.start();

  std::array<float, 480> audio{};
  generator.render(audio);

  const auto status = generator.status();
  const bool hasSignal = std::any_of(audio.begin(), audio.end(), [](float sample) {
    return sample != 0.0F;
  });
  if (status.samplePosition != audio.size() || !hasSignal) {
    std::cerr << "Expected LTC audio and an advanced sample position\n";
    return 1;
  }

  std::cout << "Rendered " << status.samplePosition << " LTC samples\n";
}
