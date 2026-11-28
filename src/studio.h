#pragma once
#include <mmsystem.h>
#include <vector>
#include <functional>

class Timeline : public QWidget {
  QTableWidget *table; const QMap<QString, QVector<float>> *waves; int drag = -1; double scale = 1, pressX = 0, gap = 0;
  double num(int r, int c) const { auto *i = table->item(r, c); return i ? i->text().replace(',', '.').toDouble() : 0; }
  double speed(int r) const { return qBound(0.5, num(r, 6) / 100, 2.0); }
  void set(int r, int c, const QString &v) { if (auto *i = table->item(r, c)) i->setText(v); }
  QList<QRectF> clips(double &total) const { // x and width in seconds, y is the lane
    QList<QRectF> out; double end[3]{}; total = 60;
    for (int r = 0; r < table->rowCount(); ++r) {
      auto *name = table->item(r, 0); double length = name ? waves->value(name->text()).size() / 20.0 : 0;
      double to = num(r, 4) > 0 ? qMin(num(r, 4), length) : length, len = qMax(0.0, to - num(r, 3)) / speed(r);
      int t = qBound(1, int(num(r, 1)), 3) - 1; double x = end[t] + qMax(0.0, num(r, 2));
      end[t] = x + len; total = qMax(total, end[t]); out << QRectF(x, t, len, 1);
    }
    return out;
  }
  QRectF screen(const QRectF &c) const { double h = height() / 3.0; return QRectF(c.x() * scale, c.y() * h + 2, c.width() * scale, h - 4); }
  void paintEvent(QPaintEvent *) override {
    double total; auto list = clips(total); if (drag < 0) scale = width() / total;
    QPainter p(this); p.fillRect(rect(), QColor("#0d0a16"));
    for (int r = 0; r < list.size(); ++r) {
      QRectF box = screen(list[r]); p.fillRect(box, QColor(r == table->currentRow() ? "#4c3bbf" : "#251c45"));
      auto *name = table->item(r, 0); if (!name) continue;
      const auto wave = waves->value(name->text()); p.setPen(QColor("#2dd4bf"));
      for (double x = qMax(0.0, box.left()); x < qMin(box.right(), double(width())); x += 2) {
        int i = int((num(r, 3) + (x - box.left()) / scale * speed(r)) * 20);
        if (i >= 0 && i < wave.size()) { double a = wave[i] * box.height() / 2; p.drawLine(QPointF(x, box.center().y() - a), QPointF(x, box.center().y() + a)); }
      }
      p.setPen(Qt::white); p.drawText(box.adjusted(4, 2, -4, -2), Qt::AlignTop | Qt::AlignLeft, QFileInfo(name->text()).completeBaseName());
    }
  }
  void mousePressEvent(QMouseEvent *e) override {
    double total; auto list = clips(total);
    for (int r = 0; r < list.size(); ++r) if (screen(list[r]).contains(e->position())) { drag = r; pressX = e->position().x(); gap = num(r, 2); table->setCurrentCell(r, 0); }
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (drag < 0) return;
    set(drag, 2, QString::number(qMax(0.0, gap + (e->position().x() - pressX) / scale), 'f', 2));
    set(drag, 1, QString::number(qBound(1, int(e->position().y() / (height() / 3.0)) + 1, 3)));
  }
  void mouseReleaseEvent(QMouseEvent *) override { drag = -1; update(); }
public:
  Timeline(QTableWidget *t, const QMap<QString, QVector<float>> *w) : table(t), waves(w) {
    setMinimumHeight(165); auto redraw = [this] { update(); };
    connect(t->model(), &QAbstractItemModel::dataChanged, this, redraw);
    connect(t->model(), &QAbstractItemModel::rowsRemoved, this, redraw);
    connect(t, &QTableWidget::currentCellChanged, this, redraw);
  }
};

class StudioPage : public QWidget {
public:
  enum Mode { Editor, Split, Analyze, Mix, Playlist };
private:
  QTableWidget *table = new QTableWidget; QLabel *status = new QLabel;
  QMap<QString, QVector<float>> waves;
  QSpinBox *seconds = new QSpinBox; QCheckBox *option = new QCheckBox;
  QString preview = QDir::tempPath() + "/tavrynexo_preview.wav";

  bool ff(QStringList args, QByteArray *out = nullptr, QString *log = nullptr) {
    QProcess p; QEventLoop loop;
    QProgressDialog dlg(T("Working…|Traitement…|Procesando…"), T("Cancel|Annuler|Cancelar"), 0, 0, this);
    dlg.setWindowModality(Qt::ApplicationModal); dlg.setMinimumDuration(0);
    connect(&p, &QProcess::finished, &loop, &QEventLoop::quit);
    connect(&dlg, &QProgressDialog::canceled, &p, &QProcess::kill);
    p.start(QCoreApplication::applicationDirPath() + "/ffmpeg.exe", QStringList{"-hide_banner", "-nostdin"} + args);
    if (!p.waitForStarted()) { status->setText("ffmpeg.exe ?"); return false; }
    dlg.show(); if (p.state() != QProcess::NotRunning) loop.exec();
    bool ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    QString err = QString::fromUtf8(p.readAllStandardError());
    if (out) *out = p.readAllStandardOutput();
    if (log) *log = err;
    status->setText(ok ? T("Done.|Terminé.|Terminado.") : T("Failed: |Échec : |Error: ") + err.trimmed().section('\n', -1));
    return ok;
  }
  double bpm(const QString &path) {
    QByteArray raw;
    if (!ff({"-v", "error", "-i", path, "-t", "90", "-vn", "-ac", "1", "-ar", "11025", "-f", "s16le", "-"}, &raw)) return 0;
    const short *s = reinterpret_cast<const short *>(raw.constData()); const int hop = 128, n = int(raw.size() / 2) / hop;
    if (n < 500) return 0;
    std::vector<double> on(n); double last = 0, mean = 0;
    for (int i = 0; i < n; ++i) {
      double e = 0; for (int j = 0; j < hop; ++j) e += qAbs(int(s[i * hop + j]));
      on[i] = qMax(0.0, e - last); last = e; mean += on[i] / n;
    }
    for (double &x : on) x -= mean;
    const double fps = 11025.0 / hop;
    auto corr = [&](int lag) { double c = 0; for (int i = lag; i < n; ++i) c += on[i] * on[i - lag]; return c / (n - lag); };
    int best = 0; double top = 0;
    for (int lag = int(fps * 60 / 180); lag <= int(fps * 60 / 70) + 1; ++lag) { double c = corr(lag); if (c > top) { top = c; best = lag; } }
    if (!best) return 0;
    double a = corr(best - 1), c = corr(best + 1), den = a - 2 * top + c;
    double shift = den < 0 ? qBound(-0.5, 0.5 * (a - c) / den, 0.5) : 0.0;
    return 60 * fps / (best + shift);
  }
  QString cell(int r, int c) const { auto *i = table->item(r, c); return i ? i->text() : QString(); }
  double num(int r, int c) const { return cell(r, c).replace(',', '.').toDouble(); }
  void set(int r, int c, const QString &v) { table->setItem(r, c, new QTableWidgetItem(v)); }
  QPushButton *button(QBoxLayout *l, const QString &text, std::function<void()> action) {
    auto *b = new QPushButton(text); l->addWidget(b);
    connect(b, &QPushButton::clicked, this, action); return b;
  }
  void move(int step) {
    int r = table->currentRow(), n = r + step;
    if (r < 0 || n < 0 || n >= table->rowCount()) return;
    for (int c = 0; c < table->columnCount(); ++c) { auto *a = table->takeItem(r, c), *b = table->takeItem(n, c); table->setItem(r, c, b); table->setItem(n, c, a); }
    table->setCurrentCell(n, 0);
  }
  QStringList editorArgs() {
    QStringList in; QString graph, tracks[3]; int count[3] = {0, 0, 0}, used = 0;
    for (int r = 0; r < table->rowCount(); ++r) {
      in << "-i" << cell(r, 0);
      int t = qBound(1, int(num(r, 1)), 3) - 1;
      QString trim = "atrim=start=" + QString::number(qMax(0.0, num(r, 3)));
      if (num(r, 4) > 0) trim += ":end=" + QString::number(num(r, 4));
      double p = qPow(2.0, qBound(-12.0, num(r, 7), 12.0) / 12);
      QString pitch = QString("asetrate=%1,aresample=44100,atempo=%2,").arg(qRound(44100 * p)).arg(1 / p);
      graph += QString("[%1:a:0]aresample=44100,aformat=channel_layouts=stereo,%2,asetpts=PTS-STARTPTS," + pitch + "atempo=%3,volume=%4,adelay=%5:all=1[c%1];")
        .arg(r).arg(trim).arg(qBound(0.5, num(r, 6) / 100, 2.0)).arg(qMax(0.0, num(r, 5) / 100)).arg(int(qMax(0.0, num(r, 2)) * 1000));
      tracks[t] += QString("[c%1]").arg(r); ++count[t];
    }
    QString mix;
    for (int t = 0; t < 3; ++t) if (count[t]) { graph += tracks[t] + QString("concat=n=%1:v=0:a=1[t%2];").arg(count[t]).arg(t); mix += QString("[t%1]").arg(t); ++used; }
    graph += mix + QString("amix=inputs=%1:duration=longest:normalize=0,alimiter=limit=0.97:level=false").arg(used);
    if (option->isChecked()) graph += ",loudnorm=I=-16:TP=-1.5,aresample=44100";
    return in << "-filter_complex" << graph + "[out]" << "-map" << "[out]";
  }
  QStringList mixArgs() {
    QStringList in; QString graph, last = "[c0]"; double base = num(0, 1);
    for (int r = 0; r < table->rowCount(); ++r) {
      in << "-i" << cell(r, 0); double ratio = 1;
      if (option->isChecked() && base > 0 && num(r, 1) > 0) { ratio = base / num(r, 1); if (ratio < 0.85 || ratio > 1.18) ratio = 1; }
      graph += QString("[%1:a:0]aresample=44100,aformat=channel_layouts=stereo,atempo=%2[c%1];").arg(r).arg(ratio);
    }
    for (int r = 1; r < table->rowCount(); ++r) {
      QString next = QString("[m%1]").arg(r);
      graph += last + QString("[c%1]acrossfade=d=%2").arg(r).arg(seconds->value()) + next + ";"; last = next;
    }
    graph += last + "anull[out]";
    return in << "-filter_complex" << graph << "-map" << "[out]";
  }
  void exportAudio(bool mix) {
    if (!table->rowCount()) return;
    QString path = QFileDialog::getSaveFileName(this, {}, {}, "MP3 (*.mp3);;WAV (*.wav);;FLAC (*.flac)");
    if (path.isEmpty()) return;
    for (int r = 0; r < table->rowCount(); ++r) if (QFileInfo(cell(r, 0)) == QFileInfo(path)) { status->setText(T("Choose a new file name.|Choisissez un nouveau nom.|Elige un nombre nuevo.")); return; }
    QString temp = path + ".part." + QFileInfo(path).suffix();
    QStringList a = mix ? mixArgs() : editorArgs(); a << "-y";
    if (path.endsWith(".mp3", Qt::CaseInsensitive)) a << "-b:a" << "320k";
    if (ff(a << temp)) { QFile::remove(path); if (!QFile::rename(temp, path)) status->setText(temp); }
    else QFile::remove(temp);
  }
public:
  StudioPage(Mode m) {
    auto *v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0);
    QStringList heads{T("File|Fichier|Archivo")};
    if (m == Editor) heads << T("Track 1-3|Piste 1-3|Pista 1-3") << T("Gap s|Silence s|Pausa s") << T("From s|Début s|Desde s") << T("To s|Fin s|Hasta s") << "Volume %" << T("Speed %|Vitesse %|Velocidad %") << T("Pitch ±12|Hauteur ±12|Tono ±12");
    if (m == Mix) heads << "BPM";
    if (m == Analyze) heads << T("Duration|Durée|Duración") << "Peak dB" << "Mean dB" << "BPM";
    table->setColumnCount(heads.size()); table->setHorizontalHeaderLabels(heads);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto *h = new QHBoxLayout; v->addLayout(h); if (m == Editor) v->addWidget(new Timeline(table, &waves)); v->addWidget(table, 1);
    button(h, T("Add files|Ajouter des fichiers|Añadir archivos"), [this, m] {
      for (const QString &f : QFileDialog::getOpenFileNames(this, {}, {}, "Media (*.mp3 *.flac *.ogg *.wav *.aac *.m4a *.opus *.wma *.mp4 *.mkv);;All (*)")) {
        if (m == Editor) {
          QByteArray raw; if (!ff({"-v", "error", "-i", f, "-vn", "-ac", "1", "-ar", "8000", "-f", "s16le", "-"}, &raw)) break;
          const short *s = reinterpret_cast<const short *>(raw.constData()); QVector<float> w;
          for (qsizetype i = 0; i + 400 <= raw.size() / 2; i += 400) { int peak = 0; for (int j = 0; j < 400; ++j) peak = qMax(peak, qAbs(int(s[i + j]))); w << peak / 32768.f; }
          waves[f] = w;
        }
        int r = table->rowCount(); table->insertRow(r); set(r, 0, f);
        if (m == Editor) { int c = 1; for (auto d : {"1", "0", "0", "0", "100", "100", "0"}) set(r, c++, d); }
      }
    });
    button(h, T("Remove|Retirer|Quitar"), [this] { table->removeRow(table->currentRow()); });
    button(h, "▲", [this] { move(-1); }); button(h, "▼", [this] { move(1); });
    auto *b = new QHBoxLayout; v->addLayout(b);
    if (m == Editor) {
      option->setText(T("Normalize|Normaliser|Normalizar")); b->addWidget(option);
      button(b, T("Loop preview|Écoute en boucle|Vista previa en bucle"), [this] {
        PlaySoundW(nullptr, nullptr, 0);
        if (table->rowCount() && ff(editorArgs() << "-y" << preview)) PlaySoundW(reinterpret_cast<LPCWSTR>(preview.utf16()), nullptr, SND_FILENAME | SND_ASYNC | SND_LOOP);
      });
      button(b, T("Stop|Arrêter|Detener"), [] { PlaySoundW(nullptr, nullptr, 0); });
      button(b, T("Export|Exporter|Exportar"), [this] { exportAudio(false); });
    } else if (m == Split) {
      seconds->setRange(5, 3600); seconds->setValue(180); seconds->setSuffix(" s"); b->addWidget(seconds);
      button(b, T("Split selected file|Diviser le fichier choisi|Dividir el archivo elegido"), [this] {
        int r = table->currentRow(); if (r < 0) return;
        QString dir = QFileDialog::getExistingDirectory(this); if (dir.isEmpty()) return;
        QFileInfo f(cell(r, 0)); QString sub = f.completeBaseName() + "_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
        if (!QDir(dir).mkpath(sub)) return;
        QString pattern = (dir + "/" + sub).replace('%', "%%") + "/part_%03d." + f.suffix();
        ff({"-i", f.filePath(), "-map", "0:a:0", "-c", "copy", "-f", "segment", "-segment_time", QString::number(seconds->value()), "-reset_timestamps", "1", pattern});
      });
    } else if (m == Analyze) {
      button(b, T("Analyze|Analyser|Analizar"), [this] {
        for (int r = 0; r < table->rowCount(); ++r) {
          QString log; if (!ff({"-i", cell(r, 0), "-map", "0:a:0", "-af", "volumedetect", "-f", "null", "-"}, nullptr, &log)) break;
          int c = 1; for (auto re : {"Duration: ([\\d:.]+)", "max_volume: (-?[\\d.]+)", "mean_volume: (-?[\\d.]+)"}) set(r, c++, QRegularExpression(re).match(log).captured(1));
          set(r, 4, QString::number(bpm(cell(r, 0)), 'f', 1));
        }
      });
    } else if (m == Mix) {
      seconds->setRange(1, 15); seconds->setValue(6); seconds->setSuffix(" s");
      b->addWidget(new QLabel(T("Crossfade|Fondu|Fundido"))); b->addWidget(seconds);
      option->setText(T("Match tempo|Accorder le tempo|Igualar tempo")); b->addWidget(option);
      button(b, "BPM", [this] { for (int r = 0; r < table->rowCount(); ++r) { double x = bpm(cell(r, 0)); if (x <= 0) break; set(r, 1, QString::number(x, 'f', 1)); } });
      button(b, T("Export|Exporter|Exportar"), [this] { exportAudio(true); });
    } else {
      button(b, T("Save playlist|Enregistrer la liste|Guardar lista"), [this] {
        QString p = QFileDialog::getSaveFileName(this, {}, {}, "M3U8 (*.m3u8)"); if (p.isEmpty()) return;
        QByteArray data = "#EXTM3U\n"; for (int r = 0; r < table->rowCount(); ++r) data += cell(r, 0).toUtf8() + "\n";
        QFile f(p); bool ok = f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
        status->setText(ok ? T("Saved.|Enregistré.|Guardado.") : T("Failed.|Échec.|Error."));
      });
    }
    v->addWidget(status);
  }
  ~StudioPage() override { PlaySoundW(nullptr, nullptr, 0); QFile::remove(preview); }
};
