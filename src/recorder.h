#pragma once
using Microsoft::WRL::ComPtr;

class RecorderPage : public QWidget {
  QComboBox *source = new QComboBox, *windows = new QComboBox;
  QLineEdit *folder = new QLineEdit;
  QCheckBox *byTitle, *bySilence, *monitor;
  QSlider *volume = new QSlider(Qt::Horizontal);
  QProgressBar *level = new QProgressBar;
  QPushButton *record, *browse, *refresh;
  QLabel *status = new QLabel;
  QTimer timer; QElapsedTimer lastSound; QFile file; QString title; bool idle = false;
  ComPtr<IAudioClient> input, output;
  ComPtr<IAudioCaptureClient> capture;
  ComPtr<IAudioRenderClient> render;

  static BOOL CALLBACK addWindow(HWND h, LPARAM p) {
    wchar_t s[512]; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() && IsWindowVisible(h) && GetWindowTextW(h, s, 512) > 0)
      reinterpret_cast<QComboBox *>(p)->addItem(QString::fromWCharArray(s), qulonglong(h));
    return TRUE;
  }
  void listWindows() {
    windows->clear(); windows->addItem(T("None|Aucune|Ninguna"), 0);
    EnumWindows(addWindow, LPARAM(windows));
  }
  static QString clean(QString s) {
    s.remove(QRegularExpression("^\\(\\d+\\)\\s*"));
    s.remove(QRegularExpression("( [-–—] (Google Chrome|Mozilla Firefox|Microsoft.{0,2}Edge|YouTube))+$"));
    s.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"), "_");
    return s.left(100).trimmed();
  }
  bool openClient(bool playback, bool loopback, ComPtr<IAudioClient> &client) {
    ComPtr<IMMDeviceEnumerator> list; ComPtr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&list)))) return false;
    if (FAILED(list->GetDefaultAudioEndpoint(playback || loopback ? eRender : eCapture, eConsole, &device))) return false;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)client.ReleaseAndGetAddressOf()))) return false;
    WAVEFORMATEX f{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (loopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    return SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, playback ? 1000000 : 20000000, 0, &f, nullptr));
  }
  void closeFile() {
    if (!file.isOpen()) return;
    quint32 size = quint32(file.size());
    QDataStream d(&file); d.setByteOrder(QDataStream::LittleEndian);
    file.seek(4); d << quint32(size - 8); file.seek(40); d << quint32(size - 44); file.close();
  }
  bool openFile() {
    QDir dir(folder->text()); if (!dir.mkpath(".")) return false;
    QString base = title.isEmpty() ? "Recording " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") : title;
    QString path = dir.filePath(base + ".wav");
    for (int i = 2; QFile::exists(path); ++i) path = dir.filePath(QString("%1 (%2).wav").arg(base).arg(i));
    file.setFileName(path); if (!file.open(QIODevice::WriteOnly)) return false;
    QDataStream d(&file); d.setByteOrder(QDataStream::LittleEndian);
    d.writeRawData("RIFF", 4); d << quint32(36); d.writeRawData("WAVEfmt ", 8);
    d << quint32(16) << quint16(1) << quint16(2) << quint32(44100) << quint32(176400) << quint16(4) << quint16(16);
    d.writeRawData("data", 4); d << quint32(0);
    status->setText(QFileInfo(path).fileName()); return true;
  }
  void stop(const QString &message = {}) {
    timer.stop(); if (input) input->Stop(); if (output) output->Stop();
    closeFile(); capture.Reset(); render.Reset(); input.Reset(); output.Reset();
    for (QWidget *w : std::initializer_list<QWidget *>{source, windows, folder, browse, refresh}) w->setEnabled(true);
    record->setText(T("Start recording|Démarrer l’enregistrement|Iniciar grabación")); level->setValue(0);
    if (!message.isEmpty()) status->setText(message);
  }
  void start() {
    bool mic = source->currentIndex() == 1;
    bool ok = openClient(false, !mic, input) && SUCCEEDED(input->GetService(IID_PPV_ARGS(&capture)));
    if (ok && mic) ok = openClient(true, false, output) && SUCCEEDED(output->GetService(IID_PPV_ARGS(&render))) && SUCCEEDED(output->Start());
    if (!ok || FAILED(input->Start())) { stop(T("Could not open the audio device.|Impossible d’ouvrir le périphérique audio.|No se pudo abrir el dispositivo de audio.")); return; }
    for (QWidget *w : std::initializer_list<QWidget *>{source, windows, folder, browse, refresh}) w->setEnabled(false);
    title.clear(); idle = false; lastSound.start(); timer.start(15);
    record->setText(T("Stop|Arrêter|Detener"));
    status->setText(T("Waiting for sound…|En attente du son…|Esperando sonido…"));
  }
  void followTitle() {
    HWND h = HWND(windows->currentData().toULongLong());
    if (!byTitle->isChecked() || !h || !IsWindow(h)) { idle = false; return; }
    wchar_t s[512]; int n = GetWindowTextW(h, s, 512);
    QString now = clean(QString::fromWCharArray(s, n));
    idle = now.isEmpty() || now == "Spotify" || now == "Spotify Free" || now == "Spotify Premium" || now == "Advertisement";
    if (now != title) { closeFile(); title = now; }
  }
  void tick() {
    followTitle(); if (idle) closeFile();
    int peak = 0; UINT32 next = 0; HRESULT r;
    while (SUCCEEDED(r = capture->GetNextPacketSize(&next)) && next) {
      BYTE *data; UINT32 frames; DWORD flags;
      if (FAILED(r = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
      QByteArray pcm(int(frames * 4), 0);
      if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) memcpy(pcm.data(), data, pcm.size());
      capture->ReleaseBuffer(frames);
      const short *s = reinterpret_cast<const short *>(pcm.constData()); int p = 0;
      for (UINT32 i = 0; i < frames * 2; ++i) p = qMax(p, qAbs(int(s[i])));
      peak = qMax(peak, p);
      if (p > 100) lastSound.restart();
      if (!idle && !file.isOpen() && p > 100 && !openFile()) { stop(T("Cannot create the file.|Impossible de créer le fichier.|No se puede crear el archivo.")); return; }
      if (file.isOpen() && file.write(pcm) != pcm.size()) { stop(T("Cannot write to disk.|Écriture sur le disque impossible.|No se puede escribir en el disco.")); return; }
      if (file.size() > 2000000000) closeFile();
      if (render) {
        UINT32 total = 0, used = 0; output->GetBufferSize(&total); output->GetCurrentPadding(&used);
        UINT32 count = qMin(frames, total - used); BYTE *out;
        if (count && SUCCEEDED(render->GetBuffer(count, &out))) {
          float gain = monitor->isChecked() ? volume->value() / 100.f : 0.f;
          for (UINT32 i = 0; i < count * 2; ++i) reinterpret_cast<short *>(out)[i] = short(s[i] * gain);
          render->ReleaseBuffer(count, 0);
        }
      }
    }
    if (FAILED(r)) { stop(T("The audio device stopped.|Le périphérique audio s’est arrêté.|El dispositivo de audio se detuvo.")); return; }
    level->setValue(peak * 100 / 32768);
    if (bySilence->isChecked() && lastSound.elapsed() > 2000) closeFile();
  }
public:
  RecorderPage() {
    auto *f = new QFormLayout(this); f->setContentsMargins(0, 0, 0, 0);
    source->addItems({T("System audio|Son du système|Audio del sistema"), T("Microphone|Microphone|Micrófono")});
    f->addRow(T("Source|Source|Fuente"), source);
    refresh = new QPushButton(T("Refresh|Actualiser|Actualizar"));
    auto *w = new QHBoxLayout; w->addWidget(windows, 1); w->addWidget(refresh);
    windows->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    f->addRow(T("Window to follow|Fenêtre à suivre|Ventana a seguir"), w);
    folder->setText(QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Tavrynexo");
    browse = new QPushButton("…"); auto *d = new QHBoxLayout; d->addWidget(folder, 1); d->addWidget(browse);
    f->addRow(T("Output folder|Dossier de sortie|Carpeta de salida"), d);
    byTitle = new QCheckBox(T("New track when the window title changes|Nouvelle piste quand le titre change|Nueva pista cuando cambia el título"));
    bySilence = new QCheckBox(T("New track after 2 seconds of silence|Nouvelle piste après 2 secondes de silence|Nueva pista tras 2 segundos de silencio"));
    monitor = new QCheckBox(T("Listen to microphone (use headphones)|Écouter le micro (avec un casque)|Escuchar el micrófono (con auriculares)"));
    byTitle->setChecked(true); monitor->setEnabled(false); volume->setEnabled(false); volume->setValue(50);
    f->addRow(byTitle); f->addRow(bySilence); f->addRow(monitor);
    f->addRow(T("Monitoring volume|Volume d’écoute|Volumen de escucha"), volume);
    level->setTextVisible(false); f->addRow(T("Level|Niveau|Nivel"), level);
    record = new QPushButton; f->addRow(record); f->addRow(status);
    connect(source, &QComboBox::currentIndexChanged, this, [this](int i) { monitor->setEnabled(i == 1); volume->setEnabled(i == 1); });
    connect(refresh, &QPushButton::clicked, this, [this] { listWindows(); });
    connect(browse, &QPushButton::clicked, this, [this] { QString p = QFileDialog::getExistingDirectory(this, {}, folder->text()); if (!p.isEmpty()) folder->setText(p); });
    connect(record, &QPushButton::clicked, this, [this] { if (timer.isActive()) stop(T("Saved.|Enregistré.|Guardado.")); else start(); });
    connect(&timer, &QTimer::timeout, this, [this] { tick(); });
    listWindows(); stop();
  }
  ~RecorderPage() override { timer.stop(); if (input) input->Stop(); if (output) output->Stop(); closeFile(); }
};
