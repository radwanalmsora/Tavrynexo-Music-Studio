#include <QtWidgets>
#include <QSvgRenderer>
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>

static int L = 0; // 0 EN, 1 FR, 2 ES
static QString T(const char *s) { return QString::fromUtf8(s).section('|', L, L); }
#include "recorder.h"
#include "filetools.h"
#include "studio.h"
#include "discs.h"
struct Tool { const char *name, *icon; };
struct Cat { const char *name, *desc, *icon; QList<Tool> tools; };

static const QList<Cat> cats = {
 {"Record|Enregistrer|Grabar","Capture PC audio|Capturer le son du PC|Capturar audio del PC","mic",
  {{"Record audio|Enregistrer l’audio|Grabar audio","mic"}}},
 {"Rip and burn|Extraire et graver|Extraer y grabar","Audio and data discs|Disques audio et données|Discos de audio y datos","disc",
  {{"Rip CD|Extraire un CD|Extraer CD","disc"},{"Quick rip|Extraction rapide|Extracción rápida","disc"},{"Create audio CD|Créer un CD audio|Crear CD de audio","disc"},{"Copy audio CD|Copier un CD audio|Copiar CD de audio","disc"},{"Create MP3 disc|Créer un disque MP3|Crear disco MP3","disc"},{"Create mixed disc|Créer un disque mixte|Crear disco mixto","disc"}}},
 {"Modify|Modifier|Modificar","Edit and analyze|Éditer et analyser|Editar y analizar","wave",
  {{"Music editor|Éditeur musical|Editor de música","wave"},{"Split files|Diviser des fichiers|Dividir archivos","cut"},{"Cut start and end|Couper début et fin|Cortar inicio y final","cut"},{"Edit tags|Modifier les tags|Editar etiquetas","tag"},{"Convert audio|Convertir l’audio|Convertir audio","convert"},{"Analyze files|Analyser des fichiers|Analizar archivos","wave"},{"Normalize|Normaliser|Normalizar","wave"}}},
 {"Video to music|Vidéo en musique|Vídeo a música","Extract audio tracks|Extraire les pistes audio|Extraer pistas de audio","video",
  {{"Extract audio|Extraire l’audio|Extraer audio","video"}}},
 {"Mix tape|Compilation DJ|Mezcla DJ","BPM and crossfades|BPM et fondus enchaînés|BPM y fundidos cruzados","mix",
  {{"Create mix|Créer un mix|Crear mezcla","mix"}}},
 {"Cover design|Pochettes|Carátulas","Covers and labels|Pochettes et étiquettes|Carátulas y etiquetas","cover",
  {{"Edit cover|Modifier la pochette|Editar carátula","cover"}}},
 {"Organize|Organiser|Organizar","Your music library|Votre bibliothèque musicale|Tu biblioteca musical","folder",
  {{"Rename by tags|Renommer par tags|Renombrar por etiquetas","folder"}}},
 {"Playlists|Listes de lecture|Listas","Build a playlist|Créer une liste|Crear una lista","list",
  {{"New playlist|Nouvelle liste|Nueva lista","list"}}}};

static QIcon ico(const char *n) { return QIcon(QString(":/assets/%1.svg").arg(n)); }

class Window : public QWidget {
  QVBoxLayout *root; QWidget *body = nullptr; int cat = 0; const Tool *tool = nullptr;
  QSvgRenderer bg{QString(":/assets/background.svg")};
  void paintEvent(QPaintEvent *) override { QPainter p(this); bg.render(&p, QRectF(rect())); }
  QPushButton *button(const QString &text, const char *icon = nullptr) {
    auto *b = new QPushButton(text); b->setCursor(Qt::PointingHandCursor);
    if (icon) { b->setIcon(ico(icon)); b->setIconSize({44, 44}); }
    return b;
  }
  void later() { QTimer::singleShot(0, this, [this] { build(); }); }
  void preview(QVBoxLayout *v) {
    QString id = QString::fromUtf8(tool->icon);
    if (id == "mic") { v->addWidget(new RecorderPage); return; }
    int m = id == "convert" ? FilePage::Convert : id == "video" ? FilePage::Extract : id == "tag" ? FilePage::Tags : id == "folder" ? FilePage::Rename
      : QString::fromUtf8(tool->name).startsWith("Normalize") ? FilePage::Normalize : -1;
    if (m >= 0) { v->addWidget(new FilePage(FilePage::Mode(m)), 1); return; }
    QString n = QString::fromUtf8(tool->name);
    int e = n.startsWith("Split") ? StudioPage::Split : n.startsWith("Analyze") ? StudioPage::Analyze : id == "mix" ? StudioPage::Mix
      : id == "list" ? StudioPage::Playlist : (id == "wave" || id == "cut") ? StudioPage::Editor : -1;
    if (e >= 0) { v->addWidget(new StudioPage(StudioPage::Mode(e)), 1); return; }
    if (id == "cover") { v->addWidget(new CoverPage, 1); return; }
    if (id == "disc") {
      int d = n.startsWith("Rip") || n.startsWith("Quick") ? DiscPage::Rip : n.startsWith("Create audio") ? DiscPage::Audio : n.startsWith("Copy") ? DiscPage::Copy : DiscPage::Data;
      v->addWidget(new DiscPage(DiscPage::Mode(d)), 1); return;
    }
    if (id == "wave" || id == "cut" || id == "mix") {
      for (int i = 1; i <= 3; ++i) {
        auto *t = new QLabel(T("Track|Piste|Pista") + " " + QString::number(i));
        t->setObjectName("track"); t->setMinimumHeight(80); v->addWidget(t);
      }
    }
    auto *start = button(T("Start|Démarrer|Iniciar")); start->setEnabled(false); v->addWidget(start);
    v->addWidget(new QLabel(T("This function arrives in a later version.|Cette fonction arrivera dans une prochaine version.|Esta función llegará en una próxima versión.")));
  }
  void build() {
    if (body) { root->removeWidget(body); body->hide(); body->deleteLater(); }
    body = new QWidget; root->addWidget(body);
    auto *v = new QVBoxLayout(body); v->setContentsMargins(28, 20, 28, 24); v->setSpacing(14);
    auto *top = new QHBoxLayout; v->addLayout(top);
    auto *logo = new QLabel("Tavrynexo Music Studio"); logo->setObjectName("logo"); top->addWidget(logo); top->addStretch();
    auto *lang = new QComboBox; lang->addItems({"English", "Français", "Español"}); lang->setCurrentIndex(L); top->addWidget(lang);
    connect(lang, &QComboBox::currentIndexChanged, this, [this](int i) { L = i; QSettings().setValue("lang", i); later(); });
    if (tool) {
      auto *back = button(T("Back|Retour|Volver")); v->addWidget(back, 0, Qt::AlignLeft);
      connect(back, &QPushButton::clicked, this, [this] { tool = nullptr; later(); });
      auto *h = new QLabel(T(tool->name)); h->setObjectName("title"); v->addWidget(h);
      preview(v); v->addStretch(); return;
    }
    auto *h = new QLabel(T("What would you like to do?|Que voulez-vous faire ?|¿Qué quieres hacer?")); h->setObjectName("title"); v->addWidget(h);
    auto *row = new QHBoxLayout; row->setSpacing(24); v->addLayout(row, 1);
    auto *left = new QGridLayout; row->addLayout(left, 3);
    for (int i = 0; i < cats.size(); ++i) {
      auto *b = button(T(cats[i].name) + "\n" + T(cats[i].desc), cats[i].icon);
      b->setCheckable(true); b->setChecked(i == cat); b->setMinimumHeight(96); left->addWidget(b, i / 2, i % 2);
      connect(b, &QPushButton::clicked, this, [this, i] { cat = i; later(); });
    }
    auto *right = new QVBoxLayout; row->addLayout(right, 2);
    for (const Tool &t : cats[cat].tools) {
      auto *b = button(T(t.name), t.icon); right->addWidget(b);
      const Tool *p = &t;
      connect(b, &QPushButton::clicked, this, [this, p] { tool = p; later(); });
    }
    right->addStretch();
  }
public:
  Window() { root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); resize(1100, 720); setMinimumSize(960, 660); build(); }
};

int main(int argc, char **argv) {
  QApplication a(argc, argv);
  a.setOrganizationName("Tavrynexo"); a.setApplicationName("Tavrynexo Music Studio");
  a.setWindowIcon(QIcon(":/assets/app.png")); a.setStyle("Fusion");
  L = qBound(0, QSettings().value("lang", 0).toInt(), 2);
  a.setStyleSheet(R"(
    QWidget{color:#f3f0ff;font-family:'Segoe UI';font-size:14px}
    #logo{font-size:22px;font-weight:700} #title{font-size:28px;font-weight:300}
    QPushButton{background:rgba(20,16,31,200);border:1px solid #3c3060;border-radius:10px;padding:12px;text-align:left}
    QPushButton:hover{border-color:#8b7cf6} QPushButton:checked{border:2px solid #2dd4bf;background:#251c45}
    QPushButton:focus{border-color:#ffb454} QPushButton:disabled{color:#8a82a6}
    QComboBox,QComboBox QAbstractItemView,QListWidget{background:#1d1630;border:1px solid #3c3060;padding:6px}
    QLineEdit,QProgressBar{background:#1d1630;border:1px solid #3c3060;padding:6px} QProgressBar::chunk{background:#2dd4bf}
    QTableWidget,QHeaderView::section,QSpinBox,QDialog{background:#1d1630;border:1px solid #3c3060}
    QPlainTextEdit,QMessageBox{background:#1d1630}
    #track{background:rgba(10,8,18,210);border-left:4px solid #2dd4bf;padding:8px})");
  Window w; w.setWindowTitle("Tavrynexo Music Studio"); w.show();
  return a.exec();
}
