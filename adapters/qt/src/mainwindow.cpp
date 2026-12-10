#include "mainwindow.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaDevices>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

namespace {

QString stateName(timecode::BridgeState state) {
  switch (state) {
    case timecode::BridgeState::Locked:
      return QStringLiteral("LOCKED");
    case timecode::BridgeState::Freewheeling:
      return QStringLiteral("FREEWHEELING");
    case timecode::BridgeState::UnsupportedRate:
      return QStringLiteral("UNSUPPORTED RATE");
    case timecode::BridgeState::Unlocked:
    default:
      return QStringLiteral("UNLOCKED");
  }
}

QString directionName(timecode::Direction direction) {
  switch (direction) {
    case timecode::Direction::Forward:
      return QStringLiteral("forward");
    case timecode::Direction::Reverse:
      return QStringLiteral("reverse");
    case timecode::Direction::Stopped:
    default:
      return QStringLiteral("stopped");
  }
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle(tr("Timecode Toolkit"));
  resize(620, 580);

  auto* central = new QWidget(this);
  auto* root = new QVBoxLayout(central);

  auto* display = new QGroupBox(tr("Bridge"), central);
  auto* displayLayout = new QVBoxLayout(display);
  timecode_ = new QLabel(QStringLiteral("00:00:00:00"), display);
  auto displayFont = timecode_->font();
  displayFont.setFamilies({QStringLiteral("Menlo"),
                           QStringLiteral("Consolas"),
                           QStringLiteral("monospace")});
  displayFont.setPointSize(34);
  displayFont.setBold(true);
  timecode_->setFont(displayFont);
  timecode_->setAlignment(Qt::AlignCenter);
  state_ = new QLabel(QStringLiteral("UNLOCKED"), display);
  state_->setAlignment(Qt::AlignCenter);
  details_ = new QLabel(tr("Direction: stopped · Latency: 0 frames · Drops: 0"),
                        display);
  details_->setAlignment(Qt::AlignCenter);
  inputLevel_ = new QProgressBar(display);
  inputLevel_->setRange(0, 100);
  inputLevel_->setFormat(tr("Input level %p%"));
  displayLayout->addWidget(timecode_);
  displayLayout->addWidget(state_);
  displayLayout->addWidget(details_);
  displayLayout->addWidget(inputLevel_);
  root->addWidget(display);

  auto* config = new QGroupBox(tr("Configuration"), central);
  auto* form = new QFormLayout(config);
  mode_ = new QComboBox(config);
  mode_->addItem(tr("LTC audio → MTC MIDI"),
                 static_cast<int>(AudioEngine::Mode::LtcToMtc));
  mode_->addItem(tr("MTC MIDI → LTC audio"),
                 static_cast<int>(AudioEngine::Mode::MtcToLtc));
  rate_ = new QComboBox(config);
  rate_->addItem(QStringLiteral("23.976"),
                 static_cast<int>(timecode::RateId::Fps23_976));
  rate_->addItem(QStringLiteral("24"),
                 static_cast<int>(timecode::RateId::Fps24));
  rate_->addItem(QStringLiteral("25"),
                 static_cast<int>(timecode::RateId::Fps25));
  rate_->addItem(QStringLiteral("29.97 NDF"),
                 static_cast<int>(timecode::RateId::Fps29_97Ndf));
  rate_->addItem(QStringLiteral("29.97 DF"),
                 static_cast<int>(timecode::RateId::Fps29_97Df));
  rate_->addItem(QStringLiteral("30"),
                 static_cast<int>(timecode::RateId::Fps30));
  rate_->setCurrentIndex(5);
  channel_ = new QSpinBox(config);
  channel_->setRange(1, 1);
  channel_->setSuffix(tr(" (1-based)"));
  freewheel_ = new QSpinBox(config);
  freewheel_->setRange(0, 300);
  freewheel_->setValue(8);
  freewheel_->setSuffix(tr(" frames"));
  level_ = new QSlider(Qt::Horizontal, config);
  level_->setRange(0, 100);
  level_->setValue(80);
  level_->setToolTip(tr("LTC output amplitude"));
  form->addRow(tr("Mode"), mode_);
  form->addRow(tr("Frame rate"), rate_);
  form->addRow(tr("Audio channel"), channel_);
  form->addRow(tr("LTC output level"), level_);
  form->addRow(tr("Freewheel"), freewheel_);
  root->addWidget(config);

  auto* devices = new QGroupBox(tr("Devices"), central);
  auto* deviceForm = new QFormLayout(devices);
  audioInput_ = new QComboBox(devices);
  audioOutput_ = new QComboBox(devices);
  midiInput_ = new QComboBox(devices);
  midiOutput_ = new QComboBox(devices);
  midiAvailability_ = new QLabel(devices);
  midiAvailability_->setWordWrap(true);
  deviceForm->addRow(tr("Audio input"), audioInput_);
  deviceForm->addRow(tr("Audio output"), audioOutput_);
  deviceForm->addRow(tr("MIDI input"), midiInput_);
  deviceForm->addRow(tr("MIDI output"), midiOutput_);
  deviceForm->addRow(QString(), midiAvailability_);
  root->addWidget(devices);

  auto* actions = new QHBoxLayout;
  refresh_ = new QPushButton(tr("Refresh devices"), central);
  startStop_ = new QPushButton(tr("Start bridge"), central);
  startStop_->setDefault(true);
  actions->addWidget(refresh_);
  actions->addStretch();
  actions->addWidget(startStop_);
  root->addLayout(actions);
  setCentralWidget(central);

  statusTimer_ = new QTimer(this);
  statusTimer_->setInterval(50);
  connect(statusTimer_, &QTimer::timeout, this, &MainWindow::updateStatus);
  connect(refresh_, &QPushButton::clicked, this, &MainWindow::refreshDevices);
  connect(startStop_, &QPushButton::clicked, this,
          &MainWindow::toggleRunning);
  connect(mode_, &QComboBox::currentIndexChanged, this,
          &MainWindow::updateModeControls);
  connect(audioInput_, &QComboBox::currentIndexChanged, this,
          &MainWindow::updateChannelRange);

  midi_.setInputHandler([this](std::span<const std::uint8_t> message) {
    audio_.enqueueMidi(message);
  });
  audio_.setMidiOutput([this](std::span<const std::uint8_t> message) {
    midi_.send(message);
  });
  connect(&audio_, &AudioEngine::errorOccurred, this,
          [this](const QString& message) {
            QMessageBox::critical(this, tr("Audio error"), message);
          });

  refreshDevices();
  updateModeControls();
  statusTimer_->start();
}

void MainWindow::refreshDevices() {
  const auto oldInput = audioInput_->currentText();
  const auto oldOutput = audioOutput_->currentText();
  const auto oldMidiInput = midiInput_->currentText();
  const auto oldMidiOutput = midiOutput_->currentText();

  inputs_ = QMediaDevices::audioInputs();
  outputs_ = QMediaDevices::audioOutputs();
  audioInput_->clear();
  audioOutput_->clear();
  for (const auto& device : inputs_) {
    audioInput_->addItem(device.description());
  }
  for (const auto& device : outputs_) {
    audioOutput_->addItem(device.description());
  }

  midiInput_->clear();
  midiOutput_->clear();
  midiInput_->addItems(midi_.inputPorts());
  midiOutput_->addItems(midi_.outputPorts());
  const auto restore = [](QComboBox* box, const QString& name) {
    const auto index = box->findText(name);
    if (index >= 0) {
      box->setCurrentIndex(index);
    }
  };
  restore(audioInput_, oldInput);
  restore(audioOutput_, oldOutput);
  restore(midiInput_, oldMidiInput);
  restore(midiOutput_, oldMidiOutput);

  midiAvailability_->setText(
      midi_.available()
          ? tr("RtMidi enabled. Select a physical MIDI port.")
          : tr("RtMidi unavailable: this build can inspect audio devices, "
               "but bridging requires rebuilding with RtMidi."));
  updateChannelRange();
  updateModeControls();
}

void MainWindow::updateModeControls() {
  const auto ltcToMtc =
      mode_->currentData().toInt() ==
      static_cast<int>(AudioEngine::Mode::LtcToMtc);
  audioInput_->setEnabled(ltcToMtc && !audio_.running());
  midiOutput_->setEnabled(ltcToMtc && !audio_.running() && midi_.available());
  audioOutput_->setEnabled(!ltcToMtc && !audio_.running());
  midiInput_->setEnabled(!ltcToMtc && !audio_.running() && midi_.available());
  channel_->setEnabled(ltcToMtc && !audio_.running());
  level_->setEnabled(!ltcToMtc && !audio_.running());
  inputLevel_->setVisible(ltcToMtc);
}

void MainWindow::updateChannelRange() {
  const auto index = audioInput_->currentIndex();
  const auto channels =
      index >= 0 && index < inputs_.size()
          ? std::max(1, inputs_[index].maximumChannelCount())
          : 1;
  channel_->setMaximum(channels);
}

AudioEngine::Settings MainWindow::settings() const {
  AudioEngine::Settings result;
  result.mode =
      static_cast<AudioEngine::Mode>(mode_->currentData().toInt());
  result.rate = timecode::FrameRate::from(
      static_cast<timecode::RateId>(rate_->currentData().toInt()));
  result.channel = static_cast<std::uint32_t>(channel_->value() - 1);
  result.freewheelFrames =
      static_cast<std::uint32_t>(freewheel_->value());
  result.level = static_cast<float>(level_->value()) / 100.0F;
  return result;
}

void MainWindow::toggleRunning() {
  if (audio_.running()) {
    midi_.closeInput();
    midi_.closeOutput();
    audio_.stop();
    setControlsEnabled(true);
    startStop_->setText(tr("Start bridge"));
    updateModeControls();
    return;
  }

  const auto current = settings();
  const bool midiOpened =
      current.mode == AudioEngine::Mode::LtcToMtc
          ? midi_.openOutput(midiOutput_->currentIndex())
          : midi_.openInput(midiInput_->currentIndex());
  if (!midiOpened) {
    QMessageBox::warning(
        this, tr("MIDI unavailable"),
        midi_.errorString().isEmpty() ? tr("Select a valid MIDI port.")
                                      : midi_.errorString());
    return;
  }

  const auto inputIndex = audioInput_->currentIndex();
  const auto outputIndex = audioOutput_->currentIndex();
  const QAudioDevice input =
      inputIndex >= 0 && inputIndex < inputs_.size()
          ? inputs_[inputIndex]
          : QAudioDevice{};
  const QAudioDevice output =
      outputIndex >= 0 && outputIndex < outputs_.size()
          ? outputs_[outputIndex]
          : QAudioDevice{};
  if (!audio_.start(input, output, current)) {
    midi_.closeInput();
    midi_.closeOutput();
    return;
  }
  setControlsEnabled(false);
  startStop_->setEnabled(true);
  startStop_->setText(tr("Stop bridge"));
}

void MainWindow::setControlsEnabled(bool enabled) {
  mode_->setEnabled(enabled);
  rate_->setEnabled(enabled);
  channel_->setEnabled(enabled);
  freewheel_->setEnabled(enabled);
  level_->setEnabled(enabled);
  audioInput_->setEnabled(enabled);
  audioOutput_->setEnabled(enabled);
  midiInput_->setEnabled(enabled && midi_.available());
  midiOutput_->setEnabled(enabled && midi_.available());
  refresh_->setEnabled(enabled);
}

void MainWindow::updateStatus() {
  const auto snapshot = audio_.snapshot();
  const auto separator =
      settings().rate.dropFrame ? QLatin1Char(';') : QLatin1Char(':');
  timecode_->setText(
      QStringLiteral("%1:%2:%3%4%5")
          .arg(snapshot.value.hours, 2, 10, QLatin1Char('0'))
          .arg(snapshot.value.minutes, 2, 10, QLatin1Char('0'))
          .arg(snapshot.value.seconds, 2, 10, QLatin1Char('0'))
          .arg(separator)
          .arg(snapshot.value.frames, 2, 10, QLatin1Char('0')));
  state_->setText(stateName(snapshot.state));
  details_->setText(
      tr("Direction: %1 · Latency: %2 frames · Drops: %3")
          .arg(directionName(snapshot.direction))
          .arg(snapshot.latencyFrames, 0, 'f', 1)
          .arg(snapshot.droppedEvents));
  inputLevel_->setValue(
      std::clamp(static_cast<int>(snapshot.inputPeak * 100.0F), 0, 100));
}
