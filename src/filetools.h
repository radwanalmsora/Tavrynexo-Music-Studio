#pragma once

class FilePage : public QWidget {
public:
  enum Mode { Convert, Extract, Normalize, Tags, Rename };
private:
  Mode mode; QListWidget *list = new QListWidget; QProcess proc;
  QComboBox *device = new QComboBox, *format = new QComboBox, *rate = new QComboBox;
  QLineEdit *folder = new QLineEdit, *pattern = new QLineEdit("{artist} - {title}");
  QMap<QString, QLineEdit *> tags;
  QPushButton *add, *clear, *run; QProgressBar *progress = new QProgressBar; QLabel *status = new QLabel;
  QString out; int index = 0, failed = 0; bool busy = false;
  QString cover, lyrics;

  static QString ffmpeg() { return QCoreApplication::applicationDirPath() + "/ffmpeg.exe"; }
  static bool isOgg(const QString &s) { return s == "ogg" || s == "opus"; }
  static QMap<QString, QString> readTags(const QString &path) {
    QProcess p; QStringList a{"-v", "error", "-i", path};
    if (isOgg(QFileInfo(path).suffix().toLower())) a << "-map_metadata" << "0:s:0";
    p.start(ffmpeg(), a << "-f" << "ffmetadata" << "-");
    QMap<QString, QString> m;
    if (!p.waitForFinished(15000)) return m;
    for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).split('\n')) {
      int i = line.indexOf('=');
      if (i > 0) m[line.left(i).toLower()] = line.mid(i + 1).trimmed().replace(QRegularExpression("\\\\(.)"), "\\1");
    }
    return m;
  }
  QString target(QString base, const QString &ext) {
    base.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"), "_");
    base = base.left(150).trimmed(); if (base.isEmpty()) base = "audio";
    QDir d(folder->text()); QString p = d.filePath(base + "." + ext);
    for (int i = 2; QFile::exists(p); ++i) p = d.filePath(QString("%1 (%2).%3").arg(base).arg(i).arg(ext));
    return p;
  }
  void setBusy(bool b) {
    busy = b; add->setEnabled(!b); clear->setEnabled(!b);
    run->setText(b ? T("Cancel|Annuler|Cancelar") : T("Start|Démarrer|Iniciar"));
  }
  void next() {
    progress->setValue(index);
    if (index >= list->count()) {
      setBusy(false);
      status->setText(T("Done. Failed files: |Terminé. Fichiers en échec : |Terminado. Archivos con error: ") + QString::number(failed));
      return;
    }
    QString in = list->item(index)->text(), ext = QFileInfo(in).suffix().toLower();
    if (mode == Rename) {
      auto m = readTags(in); QString name = pattern->text(); bool complete = true;
      auto it = QRegularExpression("\\{(\\w+)\\}").globalMatch(pattern->text());
      while (it.hasNext()) { auto x = it.next(); QString v = m.value(x.captured(1).toLower()); if (v.isEmpty()) complete = false; name.replace(x.captured(0), v); }
      if (!complete || !QFile::copy(in, target(name, ext))) ++failed;
      ++index; QTimer::singleShot(0, this, [this] { if (busy) next(); }); return;
    }
    QStringList a{"-hide_banner", "-loglevel", "error", "-nostdin", "-n", "-i", in};
    if (mode == Tags) {
      if (!cover.isEmpty() && (ext == "mp3" || ext == "flac" || ext == "m4a"))
        a << "-i" << cover << "-map" << "0:a" << "-map" << "1:v" << "-c" << "copy" << "-disposition:v:0" << "attached_pic";
      else a << "-map" << "0" << "-c" << "copy";
      if (!lyrics.isEmpty()) a << (isOgg(ext) ? "-metadata:s:a:0" : "-metadata") << "lyrics=" + lyrics;
      for (auto it = tags.begin(); it != tags.end(); ++it) if (!it.value()->text().isEmpty()) {
        a << (isOgg(ext) ? "-metadata:s:a:0" : "-metadata") << it.key() + "=" + it.value()->text();
      }
    } else {
      ext = format->currentText().toLower();
      const QMap<QString, QString> codec{{"mp3","libmp3lame"},{"flac","flac"},{"ogg","libvorbis"},{"wav","pcm_s16le"},{"aac","aac"},{"opus","libopus"},{"wma","wmav2"}};
      const QString src = QFileInfo(in).suffix().toLower();
      if (mode != Extract && QStringList{"mp3", "flac", "m4a"}.contains(src) && QStringList{"mp3", "flac", "aac"}.contains(ext))
        a << "-map" << "0:a:0" << "-map" << "0:v?" << "-c:v" << "copy" << "-disposition:v" << "attached_pic";
      else a << "-vn";
      a << "-c:a" << codec[ext];
      if (ext != "flac" && ext != "wav") a << "-b:a" << rate->currentText();
      if (mode == Normalize) a << "-af" << "loudnorm=I=-16:TP=-1.5:LRA=11" << "-ar" << (ext == "opus" ? "48000" : "44100");
      if (ext == "aac") ext = "m4a";
    }
    out = target(QFileInfo(in).completeBaseName(), ext);
    status->setText(QFileInfo(in).fileName());
    proc.start(ffmpeg(), a << out);
  }
  void start() {
    if (busy) { busy = false; proc.kill(); proc.waitForFinished(3000); QFile::remove(out); setBusy(false); status->clear(); return; }
    if (!list->count()) { status->setText(T("Add files first.|Ajoutez d’abord des fichiers.|Añade archivos primero.")); return; }
    if (!QFile::exists(ffmpeg())) { status->setText("ffmpeg.exe ?"); return; }
    if (!QDir().mkpath(folder->text())) { status->setText(T("Invalid output folder.|Dossier de sortie non valide.|Carpeta de salida no válida.")); return; }
    index = failed = 0; progress->setRange(0, list->count()); setBusy(true); next();
  }
public:
  FilePage(Mode m) : mode(m) {
    auto *v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0);
    add = new QPushButton(T("Add files|Ajouter des fichiers|Añadir archivos"));
    clear = new QPushButton(T("Clear list|Vider la liste|Vaciar lista"));
    auto *h = new QHBoxLayout; h->addWidget(add); h->addWidget(clear); h->addStretch(); v->addLayout(h);
    v->addWidget(list, 1);
    auto *f = new QFormLayout; v->addLayout(f);
    if (m == Tags) {
      auto *g = new QGridLayout; int i = 0;
      for (QString k : {"title", "artist", "album", "album_artist", "genre", "date", "track", "disc", "composer"}) {
        tags[k] = new QLineEdit; g->addWidget(new QLabel(k), i / 3, i % 3 * 2); g->addWidget(tags[k], i / 3, i % 3 * 2 + 1); ++i;
      }
      f->addRow(g);
      auto *art = new QPushButton(T("Cover image|Image de pochette|Imagen de carátula"));
      auto *text = new QPushButton(T("Lyrics from text file|Paroles depuis un fichier|Letra desde un archivo"));
      auto *extra = new QHBoxLayout; extra->addWidget(art); extra->addWidget(text); f->addRow(extra);
      connect(art, &QPushButton::clicked, this, [this, art] { cover = QFileDialog::getOpenFileName(this, {}, {}, "Images (*.jpg *.jpeg *.png)"); if (!cover.isEmpty()) art->setText(QFileInfo(cover).fileName()); });
      connect(text, &QPushButton::clicked, this, [this, text] {
        QFile file(QFileDialog::getOpenFileName(this, {}, {}, "Text (*.txt)"));
        if (file.open(QIODevice::ReadOnly)) { lyrics = QString::fromUtf8(file.read(20000)); text->setText(QFileInfo(file).fileName()); } });
      f->addRow(new QLabel(T("Empty fields stay unchanged.|Les champs vides restent inchangés.|Los campos vacíos no cambian.")));
    } else if (m == Rename) {
      f->addRow(T("Name pattern|Modèle de nom|Patrón de nombre"), pattern);
    } else {
      device->addItems({T("Custom|Personnalisé|Personalizado"), "Apple", "Android"});
      format->addItems({"MP3","FLAC","OGG","WAV","AAC","OPUS","WMA"});
      rate->addItems({"128k","192k","256k","320k"}); rate->setCurrentIndex(3);
      f->addRow(T("Device|Appareil|Dispositivo"), device); f->addRow("Format", format);
      f->addRow(T("Quality|Qualité|Calidad"), rate);
      connect(device, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i) { format->setCurrentText(i == 1 ? "AAC" : "MP3"); rate->setCurrentText(i == 1 ? "256k" : "320k"); } });
    }
    folder->setText(QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Tavrynexo/Output");
    auto *browse = new QPushButton("…"); auto *d = new QHBoxLayout; d->addWidget(folder, 1); d->addWidget(browse);
    f->addRow(T("Output folder|Dossier de sortie|Carpeta de salida"), d);
    run = new QPushButton; v->addWidget(progress); v->addWidget(run); v->addWidget(status); setBusy(false);
    connect(add, &QPushButton::clicked, this, [this] {
      list->addItems(QFileDialog::getOpenFileNames(this, {}, {}, "Media (*.mp3 *.flac *.ogg *.wav *.aac *.m4a *.opus *.wma *.mp4 *.mkv *.avi *.mov *.webm);;All (*)"));
      if (mode == Tags && list->count()) { auto t = readTags(list->item(0)->text()); for (auto it = tags.begin(); it != tags.end(); ++it) it.value()->setPlaceholderText(t.value(it.key())); }
    });
    connect(clear, &QPushButton::clicked, list, &QListWidget::clear);
    connect(browse, &QPushButton::clicked, this, [this] { QString p = QFileDialog::getExistingDirectory(this, {}, folder->text()); if (!p.isEmpty() && !busy) folder->setText(p); });
    connect(run, &QPushButton::clicked, this, [this] { start(); });
    connect(&proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus s) {
      if (!busy) return;
      if (code || s != QProcess::NormalExit) { ++failed; QFile::remove(out); }
      ++index; QTimer::singleShot(0, this, [this] { if (busy) next(); });
    });
    connect(&proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
      if (e == QProcess::FailedToStart && busy) { setBusy(false); status->setText("ffmpeg.exe ?"); } });
  }
  ~FilePage() override { proc.disconnect(); if (proc.state() != QProcess::NotRunning) { proc.kill(); proc.waitForFinished(3000); QFile::remove(out); } }
};
