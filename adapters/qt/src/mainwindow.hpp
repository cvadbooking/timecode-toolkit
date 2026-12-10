#pragma once

#include "audioengine.hpp"
#include "midiengine.hpp"

#include <QAudioDevice>
#include <QMainWindow>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

class MainWindow final : public QMainWindow {
  Q_OBJECT

 public:
  explicit MainWindow(QWidget* parent = nullptr);

 private:
  void refreshDevices();
  void updateModeControls();
  void updateChannelRange();
  void toggleRunning();
  void updateStatus();
  [[nodiscard]] AudioEngine::Settings settings() const;
  void setControlsEnabled(bool enabled);

  AudioEngine audio_;
  MidiEngine midi_;
  QList<QAudioDevice> inputs_;
  QList<QAudioDevice> outputs_;

  QComboBox* mode_{nullptr};
  QComboBox* rate_{nullptr};
  QComboBox* audioInput_{nullptr};
  QComboBox* audioOutput_{nullptr};
  QComboBox* midiInput_{nullptr};
  QComboBox* midiOutput_{nullptr};
  QSpinBox* channel_{nullptr};
  QSpinBox* freewheel_{nullptr};
  QSlider* level_{nullptr};
  QPushButton* refresh_{nullptr};
  QPushButton* startStop_{nullptr};
  QLabel* timecode_{nullptr};
  QLabel* state_{nullptr};
  QLabel* details_{nullptr};
  QLabel* midiAvailability_{nullptr};
  QProgressBar* inputLevel_{nullptr};
  QTimer* statusTimer_{nullptr};
};
