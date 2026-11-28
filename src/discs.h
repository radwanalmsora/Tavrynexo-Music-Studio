#pragma once
#include <winioctl.h>
#include <ntddcdrm.h>
#include <imapi2.h>
#include <imapi2fs.h>
#include <shlwapi.h>

struct B { BSTR s; B(const QString &q) : s(SysAllocString(reinterpret_cast<const wchar_t *>(q.utf16()))) {} ~B() { SysFreeString(s); } };
static QString hex(HRESULT h) { return "0x" + QString::number(uint(h), 16); }
#define CHK(x) do { HRESULT h_ = (x); if (FAILED(h_)) return hex(h_); } while (0)

// Reads audio tracks into WAV files; "wanted" empty means all tracks
static QString ripDisc(const QString &drive, const QString &dir, QList<int> wanted) {
  HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(("\\\\.\\" + drive.left(2)).utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return "drive";
  std::unique_ptr<void, decltype(&CloseHandle)> guard(h, &CloseHandle);
  CDROM_TOC toc{}; DWORD got = 0;
  if (!DeviceIoControl(h, IOCTL_CDROM_READ_TOC, nullptr, 0, &toc, sizeof toc, &got, nullptr)) return "no audio disc";
  auto lba = [&](int i) { auto *a = toc.TrackData[i].Address; return (a[1] * 60 + a[2]) * 75 + a[3] - 150; };
  int count = toc.LastTrack - toc.FirstTrack + 1, done = 0; QByteArray buf(20 * 2352, 0);
  if (!QDir().mkpath(dir)) return "folder";
  QStringList made;
  for (int i = 0; i < count; ++i) {
    if ((toc.TrackData[i].Control & 4) || (!wanted.isEmpty() && !wanted.contains(i + 1))) continue;
    int pos = lba(i), end = lba(i + 1);
    if (i + 1 < count && (toc.TrackData[i + 1].Control & 4)) end -= 11400;
    QString path = dir + QString("/Track %1.wav").arg(i + 1, 2, 10, QChar('0'));
    for (int k = 2; QFile::exists(path); ++k) path = dir + QString("/Track %1 (%2).wav").arg(i + 1, 2, 10, QChar('0')).arg(k);
    QFile f(path); if (!f.open(QIODevice::WriteOnly)) return "file";
    quint32 size = quint32(end - pos) * 2352;
    QDataStream d(&f); d.setByteOrder(QDataStream::LittleEndian);
    d.writeRawData("RIFF", 4); d << quint32(size + 36); d.writeRawData("WAVEfmt ", 8);
    d << quint32(16) << quint16(1) << quint16(2) << quint32(44100) << quint32(176400) << quint16(4) << quint16(16);
    d.writeRawData("data", 4); d << size;
    while (pos < end) {
      RAW_READ_INFO r{}; r.DiskOffset.QuadPart = pos * 2048LL; r.SectorCount = qMin(20, end - pos); r.TrackMode = CDDA;
      if (!DeviceIoControl(h, IOCTL_CDROM_RAW_READ, &r, sizeof r, buf.data(), buf.size(), &got, nullptr) || got != r.SectorCount * 2352 || f.write(buf.constData(), got) != qint64(got)) { f.remove(); return "read error"; }
      pos += r.SectorCount;
    }
    ++done; made << QFileInfo(path).fileName();
  }
  if (!done) return "no audio tracks";
  QFile list(dir + "/playlist " + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".m3u8");
  const QByteArray text = "#EXTM3U\n" + made.join('\n').toUtf8() + "\n";
  if (!list.open(QIODevice::WriteOnly) || list.write(text) != text.size()) return "playlist";
  return {};
}

static QString burn(const QString &id, const QStringList &files, const QString &folder) {
  ComPtr<IDiscRecorder2> rec;
  CHK(CoCreateInstance(__uuidof(MsftDiscRecorder2), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&rec)));
  CHK(rec->InitializeDiscRecorder(B(id).s));
  B name("Tavrynexo");
  if (!folder.isEmpty()) {
    ComPtr<IDiscFormat2Data> data; ComPtr<IFileSystemImage> image; ComPtr<IFsiDirectoryItem> top; ComPtr<IFileSystemImageResult> result; ComPtr<IStream> stream;
    CHK(CoCreateInstance(__uuidof(MsftDiscFormat2Data), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&data)));
    CHK(CoCreateInstance(__uuidof(MsftFileSystemImage), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&image)));
    CHK(data->put_Recorder(rec.Get())); CHK(data->put_ClientName(name.s));
    CHK(image->ChooseImageDefaults(rec.Get())); CHK(image->get_Root(&top));
    CHK(top->AddTree(B(QDir::toNativeSeparators(folder)).s, VARIANT_FALSE));
    CHK(image->CreateResultImage(&result)); CHK(result->get_ImageStream(&stream));
    CHK(data->Write(stream.Get())); return {};
  }
  // Convert every file to sector-aligned PCM before touching the disc
  QTemporaryDir temp; QStringList raw;
  for (const QString &in : files) {
    QString out = temp.filePath(QString::number(raw.size()) + ".pcm"); QProcess p;
    p.start(QCoreApplication::applicationDirPath() + "/ffmpeg.exe", {"-v", "error", "-nostdin", "-i", in, "-map", "0:a:0", "-ar", "44100", "-ac", "2", "-f", "s16le", out});
    if (!p.waitForStarted() || !p.waitForFinished(-1) || p.exitCode()) return "ffmpeg: " + in;
    QFile f(out); if (!f.open(QIODevice::ReadWrite)) return "file";
    qint64 size = qMax<qint64>(f.size(), 300 * 2352);
    if (!f.resize((size + 2351) / 2352 * 2352)) return "disk full";
    raw << out;
  }
  ComPtr<IDiscFormat2TrackAtOnce> audio;
  CHK(CoCreateInstance(__uuidof(MsftDiscFormat2TrackAtOnce), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&audio)));
  CHK(audio->put_Recorder(rec.Get())); CHK(audio->put_ClientName(name.s)); CHK(audio->PrepareMedia());
  HRESULT h = S_OK;
  for (const QString &path : raw) {
    ComPtr<IStream> s;
    h = SHCreateStreamOnFileEx(reinterpret_cast<LPCWSTR>(path.utf16()), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &s);
    if (SUCCEEDED(h)) h = audio->AddAudioTrack(s.Get());
    if (FAILED(h)) break;
  }
  HRESULT closed = audio->ReleaseMedia(); CHK(h); CHK(closed); return {};
}

class DiscPage : public QWidget {
public:
  enum Mode { Rip, Audio, Copy, Data };
private:
  QComboBox *drive = new QComboBox, *recorder = new QComboBox;
  QListWidget *list = new QListWidget; QLabel *status = new QLabel;
  bool work(std::function<QString()> job) {
    QString error; QEventLoop loop;
    QThread *t = QThread::create([&] { CoInitializeEx(nullptr, COINIT_MULTITHREADED); error = job(); CoUninitialize(); });
    connect(t, &QThread::finished, &loop, &QEventLoop::quit);
    QWidget *top = window(); top->setEnabled(false);
    status->setText(T("Working… do not close the program.|Traitement… ne fermez pas le programme.|Procesando… no cierres el programa."));
    t->start(); loop.exec(); t->wait(); delete t; top->setEnabled(true);
    status->setText(error.isEmpty() ? T("Done.|Terminé.|Terminado.") : T("Failed: |Échec : |Error: ") + error);
    return error.isEmpty();
  }
  bool confirm() { return QMessageBox::question(this, "Tavrynexo", T("Insert a blank disc. Burn now?|Insérez un disque vierge. Graver ?|Inserta un disco vacío. ¿Grabar?")) == QMessageBox::Yes; }
public:
  DiscPage(Mode m) {
    auto *v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0);
    for (const QFileInfo &d : QDir::drives()) if (GetDriveTypeW(reinterpret_cast<LPCWSTR>(d.filePath().utf16())) == DRIVE_CDROM) drive->addItem(d.filePath());
    ComPtr<IDiscMaster2> master; LONG n = 0;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MsftDiscMaster2), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&master)))) master->get_Count(&n);
    for (LONG i = 0; i < n; ++i) {
      BSTR id = nullptr, product = nullptr; ComPtr<IDiscRecorder2> r;
      if (SUCCEEDED(master->get_Item(i, &id)) && SUCCEEDED(CoCreateInstance(__uuidof(MsftDiscRecorder2), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&r))) && SUCCEEDED(r->InitializeDiscRecorder(id))) {
        r->get_ProductId(&product); recorder->addItem(QString::fromWCharArray(product ? product : L"Recorder"), QString::fromWCharArray(id));
      }
      SysFreeString(id); SysFreeString(product);
    }
    auto *f = new QFormLayout; v->addLayout(f);
    if (m == Rip || m == Copy) f->addRow(T("Source drive|Lecteur source|Unidad de origen"), drive); else drive->hide();
    if (m != Rip) f->addRow(T("Recorder|Graveur|Grabadora"), recorder); else recorder->hide();
    if (m == Audio) {
      auto *add = new QPushButton(T("Add files|Ajouter des fichiers|Añadir archivos")); v->addWidget(add);
      connect(add, &QPushButton::clicked, this, [this] { list->addItems(QFileDialog::getOpenFileNames(this)); });
    }
    if (m == Rip) list->addItem(T("All tracks are saved as WAV.|Toutes les pistes sont enregistrées en WAV.|Todas las pistas se guardan en WAV."));
    v->addWidget(list, 1); list->setVisible(m == Audio || m == Rip);
    auto *go = new QPushButton(T("Start|Démarrer|Iniciar")); v->addWidget(go); v->addWidget(status);
    connect(go, &QPushButton::clicked, this, [this, m] {
      QString source = drive->currentText(), id = recorder->currentData().toString();
      if ((m == Rip || m == Copy) && source.isEmpty()) { status->setText(T("No disc drive.|Aucun lecteur.|No hay unidad.")); return; }
      if (m != Rip && id.isEmpty()) { status->setText(T("No recorder.|Aucun graveur.|No hay grabadora.")); return; }
      if (m == Rip) {
        QString dir = QFileDialog::getExistingDirectory(this); if (!dir.isEmpty()) work([=] { return ripDisc(source, dir, {}); });
      } else if (m == Audio) {
        QStringList files; for (int i = 0; i < list->count(); ++i) files << list->item(i)->text();
        if (!files.isEmpty() && confirm()) work([=] { return burn(id, files, {}); });
      } else if (m == Data) {
        QString dir = QFileDialog::getExistingDirectory(this); if (!dir.isEmpty() && confirm()) work([=] { return burn(id, {}, dir); });
      } else {
        QTemporaryDir temp; QString dir = temp.path();
        if (!work([=] { return ripDisc(source, dir, {}); }) || !confirm()) return;
        QStringList files; for (const QFileInfo &x : QDir(dir).entryInfoList({"*.wav"}, QDir::Files, QDir::Name)) files << x.filePath();
        work([=] { return burn(id, files, {}); });
      }
    });
  }
};

class CoverPage : public QWidget {
  QComboBox *kind = new QComboBox; QLineEdit *title = new QLineEdit, *artist = new QLineEdit;
  QPlainTextEdit *tracks = new QPlainTextEdit; QLabel *view = new QLabel; QImage picture; QColor color{"#24194a"};
  QSizeF mm() const { int k = kind->currentIndex(); return k == 0 ? QSizeF(121, 120) : k == 1 ? QSizeF(151, 118) : QSizeF(118, 118); }
  QImage image() const {
    const double s = 300 / 25.4; QSize size = (mm() * s).toSize(); QImage img(size, QImage::Format_ARGB32);
    img.fill(Qt::white); QPainter p(&img); p.setRenderHint(QPainter::Antialiasing);
    QRect r = img.rect(); QPainterPath shape;
    if (kind->currentIndex() == 2) { shape.addEllipse(r); shape.addEllipse(QPointF(r.center()), 11 * s, 11 * s); p.setClipPath(shape); }
    p.fillRect(r, color);
    if (!picture.isNull()) { QImage c = picture.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation); p.drawImage(0, 0, c, (c.width() - size.width()) / 2, (c.height() - size.height()) / 2); p.fillRect(r, QColor(0, 0, 0, 90)); }
    p.setPen(Qt::white); QFont font("Segoe UI"); font.setPixelSize(int(9 * s)); font.setBold(true); p.setFont(font);
    QRect box = r.adjusted(int(10 * s), int(8 * s), int(-10 * s), int(-8 * s));
    p.drawText(box, Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, title->text());
    font.setPixelSize(int(5 * s)); font.setBold(false); p.setFont(font);
    p.drawText(box, Qt::AlignBottom | Qt::AlignHCenter | Qt::TextWordWrap, artist->text());
    if (kind->currentIndex() == 1) { font.setPixelSize(int(3.5 * s)); p.setFont(font); p.drawText(box.adjusted(0, int(24 * s), 0, int(-12 * s)), Qt::TextWordWrap, tracks->toPlainText()); }
    return img;
  }
  void refresh() { view->setPixmap(QPixmap::fromImage(image().scaled(360, 360, Qt::KeepAspectRatio, Qt::SmoothTransformation))); }
public:
  CoverPage() {
    auto *h = new QHBoxLayout(this); auto *f = new QFormLayout; h->addLayout(f, 1); h->addWidget(view);
    kind->addItems({T("Front cover|Couverture avant|Portada"), T("Back inlay|Jaquette arrière|Contraportada"), T("Disc label|Étiquette de disque|Etiqueta del disco")});
    f->addRow(T("Type|Type|Tipo"), kind); f->addRow(T("Title|Titre|Título"), title); f->addRow(T("Artist|Artiste|Artista"), artist);
    f->addRow(T("Track list|Pistes|Pistas"), tracks);
    auto *pic = new QPushButton(T("Background image|Image de fond|Imagen de fondo")), *col = new QPushButton(T("Color|Couleur|Color")), *save = new QPushButton(T("Export PNG or PDF|Exporter PNG ou PDF|Exportar PNG o PDF"));
    f->addRow(pic); f->addRow(col); f->addRow(save);
    connect(kind, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(title, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(artist, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(tracks, &QPlainTextEdit::textChanged, this, [this] { refresh(); });
    connect(pic, &QPushButton::clicked, this, [this] { QString p = QFileDialog::getOpenFileName(this, {}, {}, "Images (*.png *.jpg *.jpeg)"); if (!p.isEmpty()) { picture.load(p); refresh(); } });
    connect(col, &QPushButton::clicked, this, [this] { QColor c = QColorDialog::getColor(color, this); if (c.isValid()) { color = c; picture = {}; refresh(); } });
    connect(save, &QPushButton::clicked, this, [this] {
      QString p = QFileDialog::getSaveFileName(this, {}, {}, "PNG (*.png);;PDF (*.pdf)"); if (p.isEmpty()) return;
      if (!p.endsWith(".pdf", Qt::CaseInsensitive)) { if (!image().save(p)) QMessageBox::warning(this, "Tavrynexo", "Error"); return; }
      QPdfWriter pdf(p); pdf.setResolution(300); pdf.setPageSize(QPageSize(mm(), QPageSize::Millimeter)); pdf.setPageMargins(QMarginsF());
      QPainter paint(&pdf); if (!paint.isActive()) { QMessageBox::warning(this, "Tavrynexo", "Error"); return; }
      paint.drawImage(QRect(0, 0, pdf.width(), pdf.height()), image());
    });
    refresh();
  }
};
