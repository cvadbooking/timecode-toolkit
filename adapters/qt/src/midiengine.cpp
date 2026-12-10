#include "midiengine.hpp"

#include <utility>
#include <vector>

#if TIMECODE_QT_HAS_RTMIDI
#include <RtMidi.h>
#endif

struct MidiEngine::Impl {
  InputHandler handler;
  QString error;
#if TIMECODE_QT_HAS_RTMIDI
  std::unique_ptr<RtMidiIn> input;
  std::unique_ptr<RtMidiOut> output;
  std::vector<unsigned char> sendBuffer;

  static void callback(double, std::vector<unsigned char>* message,
                       void* context) noexcept {
    auto* self = static_cast<Impl*>(context);
    if (self && self->handler && message && !message->empty()) {
      self->handler(std::span<const std::uint8_t>(
          message->data(), message->size()));
    }
  }
#endif
};

MidiEngine::MidiEngine() : impl_(std::make_unique<Impl>()) {
#if TIMECODE_QT_HAS_RTMIDI
  try {
    impl_->sendBuffer.reserve(1024);
    impl_->input = std::make_unique<RtMidiIn>();
    impl_->output = std::make_unique<RtMidiOut>();
    impl_->input->ignoreTypes(false, false, false);
  } catch (const RtMidiError& error) {
    impl_->error = QString::fromStdString(error.getMessage());
    impl_->input.reset();
    impl_->output.reset();
  }
#else
  impl_->error = QStringLiteral("RtMidi support was not built.");
#endif
}

MidiEngine::~MidiEngine() {
  closeInput();
  closeOutput();
}

bool MidiEngine::available() const noexcept {
#if TIMECODE_QT_HAS_RTMIDI
  return impl_->input && impl_->output;
#else
  return false;
#endif
}

QStringList MidiEngine::inputPorts() const {
  QStringList ports;
#if TIMECODE_QT_HAS_RTMIDI
  if (!impl_->input) {
    return ports;
  }
  try {
    const auto count = impl_->input->getPortCount();
    for (unsigned int index = 0; index < count; ++index) {
      ports.push_back(
          QString::fromStdString(impl_->input->getPortName(index)));
    }
  } catch (const RtMidiError&) {
  }
#endif
  return ports;
}

QStringList MidiEngine::outputPorts() const {
  QStringList ports;
#if TIMECODE_QT_HAS_RTMIDI
  if (!impl_->output) {
    return ports;
  }
  try {
    const auto count = impl_->output->getPortCount();
    for (unsigned int index = 0; index < count; ++index) {
      ports.push_back(
          QString::fromStdString(impl_->output->getPortName(index)));
    }
  } catch (const RtMidiError&) {
  }
#endif
  return ports;
}

bool MidiEngine::openInput(int index) {
#if TIMECODE_QT_HAS_RTMIDI
  if (!impl_->input || index < 0 ||
      static_cast<unsigned int>(index) >= impl_->input->getPortCount()) {
    impl_->error = QStringLiteral("Invalid MIDI input port.");
    return false;
  }
  try {
    closeInput();
    impl_->input->openPort(static_cast<unsigned int>(index),
                           "Timecode Toolkit Input");
    impl_->input->setCallback(&Impl::callback, impl_.get());
    impl_->error.clear();
    return true;
  } catch (const RtMidiError& error) {
    impl_->error = QString::fromStdString(error.getMessage());
    return false;
  }
#else
  (void)index;
  return false;
#endif
}

bool MidiEngine::openOutput(int index) {
#if TIMECODE_QT_HAS_RTMIDI
  if (!impl_->output || index < 0 ||
      static_cast<unsigned int>(index) >= impl_->output->getPortCount()) {
    impl_->error = QStringLiteral("Invalid MIDI output port.");
    return false;
  }
  try {
    closeOutput();
    impl_->output->openPort(static_cast<unsigned int>(index),
                            "Timecode Toolkit Output");
    impl_->error.clear();
    return true;
  } catch (const RtMidiError& error) {
    impl_->error = QString::fromStdString(error.getMessage());
    return false;
  }
#else
  (void)index;
  return false;
#endif
}

void MidiEngine::closeInput() {
#if TIMECODE_QT_HAS_RTMIDI
  if (impl_->input && impl_->input->isPortOpen()) {
    impl_->input->cancelCallback();
    impl_->input->closePort();
  }
#endif
}

void MidiEngine::closeOutput() {
#if TIMECODE_QT_HAS_RTMIDI
  if (impl_->output && impl_->output->isPortOpen()) {
    impl_->output->closePort();
  }
#endif
}

void MidiEngine::send(
    std::span<const std::uint8_t> message) noexcept {
#if TIMECODE_QT_HAS_RTMIDI
  if (!impl_->output || !impl_->output->isPortOpen() || message.empty() ||
      message.size() > impl_->sendBuffer.capacity()) {
    return;
  }
  try {
    impl_->sendBuffer.assign(message.begin(), message.end());
    impl_->output->sendMessage(&impl_->sendBuffer);
  } catch (const RtMidiError& error) {
    impl_->error = QString::fromStdString(error.getMessage());
  }
#else
  (void)message;
#endif
}

void MidiEngine::setInputHandler(InputHandler handler) {
  impl_->handler = std::move(handler);
}

QString MidiEngine::errorString() const { return impl_->error; }
