#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>

class MidiEngine {
 public:
  using InputHandler = std::function<void(std::span<const std::uint8_t>)>;

  MidiEngine();
  ~MidiEngine();

  MidiEngine(const MidiEngine&) = delete;
  MidiEngine& operator=(const MidiEngine&) = delete;

  [[nodiscard]] bool available() const noexcept;
  [[nodiscard]] QStringList inputPorts() const;
  [[nodiscard]] QStringList outputPorts() const;
  bool openInput(int index);
  bool openOutput(int index);
  void closeInput();
  void closeOutput();
  void send(std::span<const std::uint8_t> message) noexcept;
  void setInputHandler(InputHandler handler);
  [[nodiscard]] QString errorString() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
