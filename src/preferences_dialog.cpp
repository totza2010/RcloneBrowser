#include "preferences_dialog.h"
#include "api_server.h"
#include "hub_nodes.h"
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QJsonObject>
#include <QLineEdit>
#include <QPointer>
#include <QTableWidget>
#include "window_language.h"
#include "program_settings.h"
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include "app_settings.h"
#include "completers.h"
#include "debug_log.h"
#include "rclone_flags.h"
#include "utils.h"
#include <QDesktopServices>
#include <QFileDialog>
#include <QSystemTrayIcon>
#include <QDateTime>
#include <QLocale>
#include <QTimer>
#include <QColor>
#include <memory>
#include "job_stats.h"
#include <QUrl>

PreferencesDialog::PreferencesDialog(QWidget *parent) : QDialog(parent) {

  ui.setupUi(this);

  // The language of the window's words. A tab of its own, made here: the
  // .ui file has no place for it.
  {
    auto *page = new QWidget(this);
    auto *layout = new QFormLayout(page);
    auto *choice = new QComboBox(page);
    choice->addItem(tr("The language this computer is set to"), QString());
    for (const QString &language : WindowLanguage::Available()) {
      choice->addItem(WindowLanguage::NameOf(language), language);
    }
    choice->setCurrentIndex(qMax(0, choice->findData(WindowLanguage::Chosen())));
    layout->addRow(tr("Language"), choice);
    auto *note = new QLabel(
        tr("Used from the next time the program is opened. The web page has "
           "its own choice. To add a language, see docs/TRANSLATING.md."),
        page);
    note->setWordWrap(true);
    layout->addRow(note);
    ui.tabWidget->addTab(page, tr("Language"));
    QObject::connect(this, &QDialog::accepted, this, [choice]() {
      WindowLanguage::Choose(choice->currentData().toString());
    });
  }

  // The page's "Program settings", here too: the same two values, kept in
  // one place (ProgramSettings), and shown but fixed when the environment
  // sets them.
  {
    auto *page = new QWidget(this);
    auto *layout = new QFormLayout(page);
    auto *idle = new QSpinBox(page);
    idle->setRange(0, 10080);
    idle->setSuffix(tr(" minutes"));
    idle->setSpecialValueText(tr("never"));
    idle->setValue(ProgramSettings::StreamIdleMinutes());
    idle->setEnabled(!ProgramSettings::StreamIdleFromEnvironment());
    if (!idle->isEnabled()) {
      idle->setToolTip(tr("RB_STREAM_IDLE_MINUTES sets it"));
    }
    layout->addRow(tr("A stream stops after not being played for"), idle);

    auto *roots = new QPlainTextEdit(page);
    roots->setPlainText(ProgramSettings::LocalRoots().join('\n'));
    roots->setEnabled(!ProgramSettings::LocalRootsFromEnvironment());
    roots->setPlaceholderText(tr("empty: every folder of this machine"));
    auto *add = new QPushButton(tr("Add folder…"), page);
    add->setEnabled(roots->isEnabled());
    QObject::connect(add, &QPushButton::clicked, this, [this, roots]() {
      const QString folder = QFileDialog::getExistingDirectory(
          this, tr("A folder the API may use"));
      if (!folder.isEmpty()) {
        roots->appendPlainText(folder);
      }
    });
    auto *rootsBox = new QVBoxLayout();
    rootsBox->addWidget(roots);
    rootsBox->addWidget(add, 0, Qt::AlignLeft);
    layout->addRow(tr("Folders the web page and API may use"), rootsBox);
    auto *note = new QLabel(
        tr("One folder a line. Keys and the web page reach no folder of this "
           "machine outside them; with none, they reach every folder. "
           "What RB_STREAM_IDLE_MINUTES or RB_LOCAL_ROOTS sets is fixed here."),
        page);
    note->setWordWrap(true);
    layout->addRow(note);
    ui.tabWidget->addTab(page, tr("Web page"));

    QObject::connect(this, &QDialog::accepted, this, [this, idle, roots]() {
      QString why;
      if (idle->isEnabled() &&
          !ProgramSettings::SetStreamIdleMinutes(idle->value(), &why)) {
        QMessageBox::warning(this, tr("Web page"), why);
      }
      if (roots->isEnabled() &&
          !ProgramSettings::SetLocalRoots(
              roots->toPlainText().split('\n', Qt::SkipEmptyParts), &why)) {
        QMessageBox::warning(this, tr("Web page"), why);
      }
    });
  }

  // How much rclone writes into a transfer's log -- the same value the
  // page's Program settings changes (ProgramSettings).
  {
    auto *page = new QWidget(this);
    auto *layout = new QFormLayout(page);
    auto *level = new QComboBox(page);
    level->setObjectName(QStringLiteral("rcloneLogLevel"));
    const QMap<QString, QString> words = {
        {QStringLiteral("ERROR"), tr("ERROR — only what went wrong")},
        {QStringLiteral("NOTICE"), tr("NOTICE — and rclone's notices")},
        {QStringLiteral("INFO"), tr("INFO — and each file copied (the usual)")},
        {QStringLiteral("DEBUG"), tr("DEBUG — everything rclone does; long")}};
    for (const QString &one : ProgramSettings::RcloneLogLevels()) {
      level->addItem(words.value(one, one), one);
    }
    level->setCurrentIndex(qMax(0, level->findData(ProgramSettings::RcloneLogLevel())));
    level->setEnabled(!ProgramSettings::RcloneLogLevelFromEnvironment());
    if (!level->isEnabled()) {
      level->setToolTip(tr("RB_RCLONE_LOG_LEVEL sets it"));
    }
    layout->addRow(tr("How much rclone writes into a transfer's log"), level);
    auto *note = new QLabel(tr("From the next transfer on. What it wrote is under each job's "
                               "Log, here and on the web page."),
                            page);
    note->setWordWrap(true);
    layout->addRow(note);
    ui.tabWidget->addTab(page, tr("Logs"));
    QObject::connect(this, &QDialog::accepted, this, [this, level]() {
      QString why;
      if (level->isEnabled() &&
          !ProgramSettings::SetRcloneLogLevel(level->currentData().toString(), &why)) {
        QMessageBox::warning(this, tr("Logs"), why);
      }
    });
  }

  // Other machines reached through this one (H3): the web page's Machines
  // tab, here too, over the same list (HubNodes). Changes are kept at once,
  // as on the page: a key typed in is not held until OK.
  addMachinesTab();

  // hide elements used for testing only

  ui.cb_font_6->hide();
  ui.cb_font_7->hide();
  ui.cb_font_8->hide();
  ui.cb_font_9->hide();

  ui.cb_button_4->hide();

  ui.cb_remote_xxl->hide();

// dark mode option for all systems but latest macOS
// on macOS Mojave or newer dark mode is managed by OS
#if defined(Q_OS_MACOS)
  QString sysInfo = QSysInfo::productVersion();
  if (sysInfo == "10.9" || sysInfo == "10.10" || sysInfo == "10.11" ||
      sysInfo == "10.12" || sysInfo == "10.13") {
  } else {
    ui.darkMode->hide();
    // ui.darkMode_info->hide();
  }
#endif

  // images as tooltips - one picture tells more...
  ui.cb_textandicon->setToolTip(
      tr("<img src=':media/images/tooltips/textandicon.png'>"));
  ui.cb_icononly->setToolTip(
      tr("<img src=':media/images/tooltips/icononly.png'>"));
  ui.cb_textonly->setToolTip(
      tr("<img src=':media/images/tooltips/textonly.png'>"));
  ui.cb_icons_colour_black->setToolTip(
      tr("<img src=':media/images/tooltips/iconsblack.png'>"));
  ui.cb_icons_colour_white->setToolTip(
      tr("<img src=':media/images/tooltips/iconswhite.png'>"));
  ui.cb_longList->setToolTip(
      tr("<img src=':media/images/tooltips/listlong.png'>"));
  ui.cb_list->setToolTip(tr("<img src=':media/images/tooltips/listwrap.png'>"));
  ui.cb_tiles->setToolTip(tr("<img src=':media/images/tooltips/tiles.png'>"));

  auto settings = GetSettings();

  // set minimumWidth based on font size
  int fontsize = 0;
  fontsize = (settings->value("Settings/fontSize").toInt());

  setMinimumWidth(minimumWidth() + (fontsize * 30));

  // lock vertical resizing
  resize(0, 0);
  adjustSize();
  resize(0, 0);
  setMaximumHeight(this->height());

  ui.rclone->setFocus(Qt::FocusReason::OtherFocusReason);

  // Every free-text field on this page either holds rclone flags or a path,
  // and both were previously typed blind: a mistyped flag is only found when
  // a job fails, and a mistyped path when a transfer goes to the wrong place.
  //
  // The flag list is whatever the configured rclone reports, so a teldrive
  // build offers its --teldrive-* flags and a mainline one does not.
  for (QLineEdit *options :
       {ui.defaultRcloneOptions, ui.defaultDownloadOptions,
        ui.defaultUploadOptions, ui.mount}) {
    InstallRcloneFlagCompleter(options);
  }

  InstallPathCompleter(ui.rclone, PathKind::AnyFile);
  InstallPathCompleter(ui.rcloneConf, PathKind::AnyFile);
  InstallPathCompleter(ui.defaultDownloadDir, PathKind::Directory);
  InstallPathCompleter(ui.defaultUploadDir, PathKind::Directory);

  QObject::connect(ui.rcloneBrowse, &QPushButton::clicked, this, [=]() {
    QString rclone = QFileDialog::getOpenFileName(
        this, "Select rclone executable", ui.rclone->text());
    if (rclone.isEmpty()) {
      return;
    }

    if (!QFileInfo(rclone).isExecutable()) {
      QMessageBox::critical(
          this, "Error",
          QString("File\n\n %1\n\n is not executable.").arg(rclone));
      return;
    }

    if (QFileInfo(rclone) == QFileInfo(qApp->applicationFilePath())) {
      QMessageBox::critical(this, "Error",
                            "You selected Rclone Browser executable!\nPlease "
                            "select rclone executable instead.");
      return;
    }

    ui.rclone->setText(rclone);
  });

  QObject::connect(ui.rcloneConfBrowse, &QPushButton::clicked, this, [=]() {
    QString rcloneConf = QFileDialog::getOpenFileName(
        this, "Select .rclone.conf location", ui.rcloneConf->text());
    if (rcloneConf.isEmpty()) {
      return;
    }

    ui.rcloneConf->setText(rcloneConf);
  });

  QObject::connect(ui.streamBrowse, &QPushButton::clicked, this, [=]() {
    QString stream = QFileDialog::getOpenFileName(
        this, "Select player for streaming", ui.stream->text());
    if (stream.isEmpty()) {
      return;
    }
    ui.stream->setText("\"" + stream + "\"" + " -");
  });

  QObject::connect(
      ui.defaultDownloadDirBrowse, &QPushButton::clicked, this, [=]() {
        QString defaultDownloadDir = QFileDialog::getExistingDirectory(
            this, "Select default download directory",
            ui.defaultDownloadDir->text());

        if (defaultDownloadDir.isEmpty()) {
          return;
        }

        ui.defaultDownloadDir->setText(defaultDownloadDir);
      });

  QObject::connect(
      ui.defaultUploadDirBrowse, &QPushButton::clicked, this, [=]() {
        QString defaultUploadDir = QFileDialog::getExistingDirectory(
            this, "Select default upload directory",
            ui.defaultUploadDir->text());

        if (defaultUploadDir.isEmpty()) {
          return;
        }

        ui.defaultUploadDir->setText(defaultUploadDir);
      });

  QObject::connect(ui.queueScriptBrowse, &QPushButton::clicked, this, [=]() {
    QString queueScript = QFileDialog::getOpenFileName(this, "Select script",
                                                       ui.queueScript->text());
    if (queueScript.isEmpty()) {
      return;
    }

    if (!QFileInfo(queueScript).isExecutable()) {
      QMessageBox::critical(
          this, "Error",
          QString("File\n\n %1\n\n is not executable.").arg(queueScript));
      return;
    }

    if (QFileInfo(queueScript) == QFileInfo(qApp->applicationFilePath())) {
      QMessageBox::critical(this, "Error",
                            "You selected RcloneBrowser executable!\nPlease "
                            "select your script executable instead.");
      return;
    }

    ui.queueScript->setText("\"" + queueScript + "\"");
  });

  QObject::connect(
      ui.transferOnScriptBrowse, &QPushButton::clicked, this, [=]() {
        QString transferOnScript = QFileDialog::getOpenFileName(
            this, "Select script", ui.transferOnScript->text());
        if (transferOnScript.isEmpty()) {
          return;
        }

        if (!QFileInfo(transferOnScript).isExecutable()) {
          QMessageBox::critical(this, "Error",
                                QString("File\n\n %1\n\n is not executable.")
                                    .arg(transferOnScript));
          return;
        }

        if (QFileInfo(transferOnScript) ==
            QFileInfo(qApp->applicationFilePath())) {
          QMessageBox::critical(
              this, "Error",
              "You selected RcloneBrowser executable!\nPlease "
              "select your script executable instead.");
          return;
        }
        ui.transferOnScript->setText("\"" + transferOnScript + "\"");
      });

  QObject::connect(
      ui.transferOffScriptBrowse, &QPushButton::clicked, this, [=]() {
        QString transferOffScript = QFileDialog::getOpenFileName(
            this, "Select script", ui.transferOffScript->text());
        if (transferOffScript.isEmpty()) {
          return;
        }

        if (!QFileInfo(transferOffScript).isExecutable()) {
          QMessageBox::critical(this, "Error",
                                QString("File\n\n %1\n\n is not executable.")
                                    .arg(transferOffScript));
          return;
        }

        if (QFileInfo(transferOffScript) ==
            QFileInfo(qApp->applicationFilePath())) {
          QMessageBox::critical(
              this, "Error",
              "You selected RcloneBrowser executable!\nPlease "
              "select your script executable instead.");
          return;
        }

        ui.transferOffScript->setText("\"" + transferOffScript + "\"");
      });

  QObject::connect(ui.closeToTray, &QCheckBox::clicked, this, [=]() {
    if (ui.closeToTray->isChecked()) {
      ui.startMinimisedToTray->setDisabled(false);
    } else {
      ui.startMinimisedToTray->setChecked(false);
      ui.startMinimisedToTray->setDisabled(true);
    }
  });

  ui.rclone->setText(
      QDir::toNativeSeparators(settings->value("Settings/rclone").toString()));
  ui.rcloneConf->setText(QDir::toNativeSeparators(
      settings->value("Settings/rcloneConf").toString()));
  ui.stream->setText(settings->value("Settings/stream").toString());

#if defined(Q_OS_OPENBSD) || defined(Q_OS_NETBSD)
  ui.mount->setText(
      settings
          ->value("Settings/mount",
                  "* mount is not supported by rclone on this system *")
          .toString());
  ui.mount->setDisabled(true);
#else
  ui.mount->setText(settings->value("Settings/mount").toString());
#endif

  ui.defaultDownloadDir->setText(QDir::toNativeSeparators(
      settings->value("Settings/defaultDownloadDir").toString()));
  ui.defaultUploadDir->setText(QDir::toNativeSeparators(
      settings->value("Settings/defaultUploadDir").toString()));
  ui.defaultDownloadOptions->setText(
      settings->value("Settings/defaultDownloadOptions").toString());
  ui.defaultUploadOptions->setText(
      settings->value("Settings/defaultUploadOptions").toString());
  ui.defaultRcloneOptions->setText(
      settings->value("Settings/defaultRcloneOptions").toString());

  ui.checkRcloneBrowserUpdates->setChecked(
      settings->value("Settings/checkRcloneBrowserUpdates", true).toBool());
  ui.checkRcloneUpdates->setChecked(
      settings->value("Settings/checkRcloneUpdates", true).toBool());

  if (QSystemTrayIcon::isSystemTrayAvailable()) {
    ui.alwaysShowInTray->setChecked(
        settings->value("Settings/alwaysShowInTray", false).toBool());
    ui.closeToTray->setChecked(
        settings->value("Settings/closeToTray", false).toBool());
    ui.startMinimisedToTray->setChecked(
        settings->value("Settings/startMinimisedToTray", false).toBool());

    if (!(settings->value("Settings/closeToTray", false).toBool())) {
      ui.startMinimisedToTray->setChecked(false);
      ui.startMinimisedToTray->setDisabled(true);
    }

    ui.notifyFinishedTransfers->setChecked(
        settings->value("Settings/notifyFinishedTransfers", true).toBool());
  } else {
    ui.alwaysShowInTray->setChecked(false);
    ui.alwaysShowInTray->setDisabled(true);
    ui.closeToTray->setChecked(false);
    ui.closeToTray->setDisabled(true);
    ui.startMinimisedToTray->setChecked(false);
    ui.startMinimisedToTray->setDisabled(true);
    ui.notifyFinishedTransfers->setChecked(false);
    ui.notifyFinishedTransfers->setDisabled(true);
  }
  ui.cb_soundNotif->setChecked(
      settings->value("Settings/soundNotif", true).toBool());

  ui.showFolderIcons->setChecked(
      settings->value("Settings/showFolderIcons", true).toBool());
  ui.showFileIcons->setChecked(
      settings->value("Settings/showFileIcons", true).toBool());
  ui.rowColors->setChecked(
      settings->value("Settings/rowColors", false).toBool());
  ui.showHidden->setChecked(
      settings->value("Settings/showHidden", true).toBool());

  ui.darkMode->setChecked(settings->value("Settings/darkMode", true).toBool());

  ui.rememberLastOptions->setChecked(
      settings->value("Settings/rememberLastOptions", true).toBool());

  if ((settings->value("Settings/buttonStyle").toString()) == "icononly") {
    ui.cb_icononly->setChecked(true);
  } else {
    if (settings->value("Settings/buttonStyle").toString() == "textonly") {
      ui.cb_textonly->setChecked(true);
    } else {
      ui.cb_textandicon->setChecked(true);
    }
  }

  if ((settings->value("Settings/iconsLayout").toString()) == "list") {
    ui.cb_list->setChecked(true);
  } else {
    if ((settings->value("Settings/iconsLayout").toString()) == "tiles") {
      ui.cb_tiles->setChecked(true);
    } else {
      ui.cb_longList->setChecked(true);
    }
  }

  if ((settings->value("Settings/iconsColour").toString()) == "white") {
    ui.cb_icons_colour_white->setChecked(true);
  } else {
    ui.cb_icons_colour_black->setChecked(true);
  }

  QString fontSize = settings->value("Settings/fontSize").toString();
  if (fontSize == "9") {
    ui.cb_font_9->setChecked(true);
  } else {
    if (fontSize == "8") {
      ui.cb_font_8->setChecked(true);
    } else {
      if (fontSize == "7") {
        ui.cb_font_7->setChecked(true);
      } else {
        if (fontSize == "6") {
          ui.cb_font_6->setChecked(true);
        } else {
          if (fontSize == "5") {
            ui.cb_font_5->setChecked(true);
          } else {
            if (fontSize == "4") {
              ui.cb_font_4->setChecked(true);
            } else {
              if (fontSize == "3") {
                ui.cb_font_3->setChecked(true);
              } else {
                if (fontSize == "2") {
                  ui.cb_font_2->setChecked(true);
                } else {
                  if (fontSize == "1") {
                    ui.cb_font_1->setChecked(true);
                  } else {
                    ui.cb_font_0->setChecked(true);
                  }
                }
              }
            }
          }
        }
      }
    }
  }

  QString buttonSize = settings->value("Settings/buttonSize").toString();
  if (buttonSize == "4") {
    ui.cb_button_4->setChecked(true);
  } else {
    if (buttonSize == "3") {
      ui.cb_button_3->setChecked(true);
    } else {
      if (buttonSize == "2") {
        ui.cb_button_2->setChecked(true);
      } else {
        if (buttonSize == "1") {
          ui.cb_button_1->setChecked(true);
        } else {
          ui.cb_button_0->setChecked(true);
        }
      }
    }
  }

  if ((settings->value("Settings/iconSize").toString()) == "S") {
    ui.cb_remote_s->setChecked(true);
  } else {
    if (settings->value("Settings/iconSize").toString() == "L") {
      ui.cb_remote_l->setChecked(true);
    } else {
      if (settings->value("Settings/iconSize").toString() == "XL") {
        ui.cb_remote_xl->setChecked(true);
      } else {
        if (settings->value("Settings/iconSize").toString() == "XXL") {
          ui.cb_remote_xxl->setChecked(true);
        } else {
          ui.cb_remote_m->setChecked(true);
        }
      }
    }
  }

  ui.info_2->setText(
      "See rclone <a "
      "href=\"https://github.com/rclone/rclone/blob/master/docs/content/"
      "faq.md#can-i-use-rclone-with-an-http-proxy\">FAQ</a> for details.");
  ui.info_2->setTextFormat(Qt::RichText);
  ui.info_2->setTextInteractionFlags(Qt::TextBrowserInteraction);
  ui.info_2->setOpenExternalLinks(true);

  if (settings->value("Settings/useProxy").toBool()) {
    ui.useProxy->setChecked(true);
  } else {
    ui.useSystemSettings->setChecked(true);
  }
  ui.http_proxy->setText(settings->value("Settings/http_proxy").toString());
  ui.https_proxy->setText(settings->value("Settings/https_proxy").toString());
  ui.no_proxy->setText(settings->value("Settings/no_proxy").toString());

  if (AppSettings::runFinishedScriptForEveryTransfer()) {
    ui.rb_jobFinishedWhen_every->setChecked(true);
  } else {
    ui.rb_jobFinishedWhen_last->setChecked(true);
  }

  ui.cb_debugLog->setChecked(AppSettings::debugLog());
  ui.logMaxFileKb->setValue(AppSettings::logMaxFileKb());
  ui.logKeepFiles->setValue(AppSettings::logKeepFiles());

  // The one thing somebody who has just ticked the box wants next.
  QObject::connect(ui.openLogFolder, &QPushButton::clicked, this, [=]() {
    const QString dir = DebugLog::logDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
  });

  ui.cb_preemptiveLoading->setChecked(
      settings->value("Settings/preemptiveLoading", true).toBool());
  if ((settings->value("Settings/preemptiveLoadingLevel").toString()) == "2") {
    ui.rb_preemptiveLoading_2->setChecked(true);
  } else {
    if (settings->value("Settings/preemptiveLoadingLevel").toString() == "1") {
      ui.rb_preemptiveLoading_1->setChecked(true);
    } else {
      ui.rb_preemptiveLoading_0->setChecked(true);
    }
  }

  ui.queueScript->setText(QDir::toNativeSeparators(
      settings->value("Settings/queueScript").toString()));
  ui.transferOnScript->setText(QDir::toNativeSeparators(
      settings->value("Settings/transferOnScript").toString()));
  ui.transferOffScript->setText(QDir::toNativeSeparators(
      settings->value("Settings/transferOffScript").toString()));

  ui.queueScriptRun->setChecked(
      settings->value("Settings/queueScriptRun", true).toBool());
  ui.jobStartScriptRun->setChecked(
      settings->value("Settings/jobStartScriptRun", true).toBool());
  ui.jobLastFinishedScriptRun->setChecked(
      settings->value("Settings/jobLastFinishedScriptRun", true).toBool());

  if (ui.queueScript->text().trimmed().isEmpty()) {
    ui.queueScriptRun->setEnabled(false);
  } else {
    ui.queueScriptRun->setEnabled(true);
  }
  if (ui.transferOnScript->text().trimmed().isEmpty()) {
    ui.jobStartScriptRun->setEnabled(false);
  } else {
    ui.jobStartScriptRun->setEnabled(true);
  }
  if (ui.transferOffScript->text().trimmed().isEmpty()) {
    ui.jobLastFinishedScriptRun->setEnabled(false);
  } else {
    ui.jobLastFinishedScriptRun->setEnabled(true);
  }

  // Which repository to watch for rclone updates used to be typed in here,
  // which meant it was usually empty or wrong. It is worked out from the
  // binary instead, so this only reports what was found.
  showDetectedRepo();
  QObject::connect(&RcloneFlagRegistry::instance(),
                   &RcloneFlagRegistry::flagsChanged, this,
                   &PreferencesDialog::showDetectedRepo);
  RcloneFlagRegistry::instance().ensureLoaded();

  QObject::connect(ui.queueScript, &QLineEdit::textChanged, this, [=]() {
    if (ui.queueScript->text().trimmed().isEmpty()) {
      ui.queueScriptRun->setEnabled(false);
      ui.queueScriptRun->setChecked(false);
    } else {
      ui.queueScriptRun->setEnabled(true);
    }
  });

  QObject::connect(ui.transferOnScript, &QLineEdit::textChanged, this, [=]() {
    if (ui.transferOnScript->text().trimmed().isEmpty()) {
      ui.jobStartScriptRun->setEnabled(false);
      ui.jobStartScriptRun->setChecked(false);
    } else {
      ui.jobStartScriptRun->setEnabled(true);
    }
  });

  QObject::connect(ui.transferOffScript, &QLineEdit::textChanged, this, [=]() {
    if (ui.transferOffScript->text().trimmed().isEmpty()) {
      ui.jobLastFinishedScriptRun->setEnabled(false);
      ui.jobLastFinishedScriptRun->setChecked(false);
    } else {
      ui.jobLastFinishedScriptRun->setEnabled(true);
    }
  });
}

PreferencesDialog::~PreferencesDialog() {}

QString PreferencesDialog::getRclone() const {
  return QDir::fromNativeSeparators(ui.rclone->text());
}

QString PreferencesDialog::getRcloneConf() const {
  return QDir::fromNativeSeparators(ui.rcloneConf->text());
}

QString PreferencesDialog::getStream() const { return ui.stream->text(); }

QString PreferencesDialog::getMount() const { return ui.mount->text(); }

QString PreferencesDialog::getDefaultDownloadDir() const {
  return QDir::fromNativeSeparators(ui.defaultDownloadDir->text());
}

QString PreferencesDialog::getDefaultUploadDir() const {
  return QDir::fromNativeSeparators(ui.defaultUploadDir->text());
}

QString PreferencesDialog::getDefaultDownloadOptions() const {
  return ui.defaultDownloadOptions->text();
}

QString PreferencesDialog::getDefaultUploadOptions() const {
  return ui.defaultUploadOptions->text();
}

QString PreferencesDialog::getDefaultRcloneOptions() const {
  return ui.defaultRcloneOptions->text();
}

bool PreferencesDialog::getCheckRcloneBrowserUpdates() const {
  return ui.checkRcloneBrowserUpdates->isChecked();
}

bool PreferencesDialog::getCheckRcloneUpdates() const {
  return ui.checkRcloneUpdates->isChecked();
}

bool PreferencesDialog::getAlwaysShowInTray() const {
  return ui.alwaysShowInTray->isChecked();
}

bool PreferencesDialog::getStartMinimisedToTray() const {
  return ui.startMinimisedToTray->isChecked();
}

bool PreferencesDialog::getCloseToTray() const {
  return ui.closeToTray->isChecked();
}

bool PreferencesDialog::getNotifyFinishedTransfers() const {
  return ui.notifyFinishedTransfers->isChecked();
}

bool PreferencesDialog::getSoundNotif() const {
  return ui.cb_soundNotif->isChecked();
}

bool PreferencesDialog::getShowFolderIcons() const {
  return ui.showFolderIcons->isChecked();
}

bool PreferencesDialog::getShowFileIcons() const {
  return ui.showFileIcons->isChecked();
}

bool PreferencesDialog::getRowColors() const {
  return ui.rowColors->isChecked();
}

bool PreferencesDialog::getShowHidden() const {
  return ui.showHidden->isChecked();
}

QString PreferencesDialog::getButtonStyle() const {
  if (ui.cb_icononly->isChecked()) {
    return "icononly";
  } else {
    if (ui.cb_textandicon->isChecked()) {
      return "textandicon";
    } else {
      return "textonly";
    }
  }
}

QString PreferencesDialog::getIconsLayout() const {
  if (ui.cb_list->isChecked()) {
    return "list";
  }
  if (ui.cb_longList->isChecked()) {
    return "longlist";
  }
  return "tiles";
}

QString PreferencesDialog::getIconsColour() const {
  if (ui.cb_icons_colour_white->isChecked()) {
    return "white";
  } else {
    return "black";
  }
}

QString PreferencesDialog::getFontSize() const {
  if (ui.cb_font_1->isChecked()) {
    return "1";
  }
  if (ui.cb_font_2->isChecked()) {
    return "2";
  }
  if (ui.cb_font_3->isChecked()) {
    return "3";
  }
  if (ui.cb_font_4->isChecked()) {
    return "4";
  }
  if (ui.cb_font_5->isChecked()) {
    return "5";
  }
  if (ui.cb_font_6->isChecked()) {
    return "6";
  }
  if (ui.cb_font_7->isChecked()) {
    return "7";
  }
  if (ui.cb_font_8->isChecked()) {
    return "8";
  }
  if (ui.cb_font_9->isChecked()) {
    return "9";
  }
  return "0";
}

QString PreferencesDialog::getButtonSize() const {
  if (ui.cb_button_1->isChecked()) {
    return "1";
  }
  if (ui.cb_button_2->isChecked()) {
    return "2";
  }
  if (ui.cb_button_3->isChecked()) {
    return "3";
  }
  if (ui.cb_button_4->isChecked()) {
    return "4";
  }
  return "0";
}

QString PreferencesDialog::getIconSize() const {
  if (ui.cb_remote_s->isChecked()) {
    return "S";
  } else {
    if (ui.cb_remote_l->isChecked()) {
      return "L";
    } else {
      if (ui.cb_remote_xl->isChecked()) {
        return "XL";
      } else {
        if (ui.cb_remote_xxl->isChecked()) {
          return "XXL";
        } else {
          return "M";
        }
      }
    }
  }
}

QString PreferencesDialog::getHttpProxy() const {
  return ui.http_proxy->text();
}

QString PreferencesDialog::getHttpsProxy() const {
  return ui.https_proxy->text();
}

QString PreferencesDialog::getNoProxy() const { return ui.no_proxy->text(); }

bool PreferencesDialog::getUseProxy() const {
  if (ui.useSystemSettings->isChecked()) {
    return false;
  } else {
    return true;
  }
}

bool PreferencesDialog::getPreemptiveLoading() const {
  return ui.cb_preemptiveLoading->isChecked();
}

QString PreferencesDialog::getJobFinishedScriptWhen() const {
  return ui.rb_jobFinishedWhen_every->isChecked() ? QStringLiteral("every")
                                                  : QStringLiteral("last");
}

bool PreferencesDialog::getDebugLog() const {
  return ui.cb_debugLog->isChecked();
}

int PreferencesDialog::getLogMaxFileKb() const {
  return ui.logMaxFileKb->value();
}

int PreferencesDialog::getLogKeepFiles() const {
  return ui.logKeepFiles->value();
}

bool PreferencesDialog::getDarkMode() const { return ui.darkMode->isChecked(); }

bool PreferencesDialog::getRememberLastOptions() const {
  return ui.rememberLastOptions->isChecked();
}

QString PreferencesDialog::getPreemptiveLoadingLevel() const {
  if (ui.rb_preemptiveLoading_2->isChecked()) {
    return "2";
  } else {
    if (ui.rb_preemptiveLoading_1->isChecked()) {
      return "1";
    } else {
      return "0";
    }
  }
}

QString PreferencesDialog::getQueueScript() const {
  return ui.queueScript->text();
}

QString PreferencesDialog::getTransferOnScript() const {
  return ui.transferOnScript->text();
}

QString PreferencesDialog::getTransferOffScript() const {
  return ui.transferOffScript->text();
}

bool PreferencesDialog::getQueueScriptRun() const {
  return ui.queueScriptRun->isChecked();
}

bool PreferencesDialog::getJobStartScriptRun() const {
  return ui.jobStartScriptRun->isChecked();
}

bool PreferencesDialog::getJobLastFinishedScriptRun() const {
  return ui.jobLastFinishedScriptRun->isChecked();
}

// ---- Machines ----------------------------------------------------------------

// Asks for a machine: its id (when new), name, address and key. False when
// cancelled; refusals of HubNodes are shown and asked again.
static bool askForMachine(QWidget *parent, const HubNodes::Node *was) {
  while (true) {
    QDialog box(parent);
    box.setWindowTitle(was ? QObject::tr("Change %1").arg(was->name) : QObject::tr("Add a machine"));
    auto *layout = new QFormLayout(&box);
    auto *id = new QLineEdit(&box);
    id->setObjectName(QStringLiteral("machineId"));
    id->setPlaceholderText(QStringLiteral("saltbox"));
    auto *name = new QLineEdit(was ? was->name : QString(), &box);
    name->setObjectName(QStringLiteral("machineName"));
    auto *url = new QLineEdit(was ? was->url.toString() : QString(), &box);
    url->setObjectName(QStringLiteral("machineUrl"));
    url->setPlaceholderText(QStringLiteral("http://saltbox.tailnet.ts.net:19999"));
    auto *desktop = new QLineEdit(was ? was->desktop.toString() : QString(), &box);
    desktop->setObjectName(QStringLiteral("machineDesktop"));
    desktop->setPlaceholderText(QObject::tr("optional: http://saltbox.tailnet.ts.net:3000"));
    auto *key = new QLineEdit(&box);
    key->setObjectName(QStringLiteral("machineKey"));
    key->setEchoMode(QLineEdit::Password);
    key->setPlaceholderText(was ? QObject::tr("kept unless changed") : QObject::tr("its admin key"));
    if (!was) {
      layout->addRow(QObject::tr("Id in the address (/n/<id>/)"), id);
    }
    layout->addRow(QObject::tr("Name"), name);
    layout->addRow(QObject::tr("Address of its web page"), url);
    layout->addRow(QObject::tr("Address of its desktop"), desktop);
    layout->addRow(QObject::tr("Key"), key);
    auto *note = new QLabel(QObject::tr("The key: on that machine's web page, the API tab, Keys for "
                                        "other programs, one with the level admin. The desktop: "
                                        "where its window is streamed (selkies), empty for one "
                                        "without a window."),
                            &box);
    note->setWordWrap(true);
    layout->addRow(note);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &box);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &box, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &box, &QDialog::reject);
    if (box.exec() != QDialog::Accepted) {
      return false;
    }
    QString why;
    bool done;
    const QString desktopText = desktop->text().trimmed();
    if (!desktopText.isEmpty() && HubNodes::Address(desktopText, &why).isEmpty()) {
      QMessageBox::warning(parent, QObject::tr("Machines"),
                           QObject::tr("The desktop address: %1").arg(why));
      continue;
    }
    if (was) {
      done = HubNodes::Update(was->id, name->text(), url->text(), key->text(), &why) &&
             HubNodes::SetDesktop(was->id, desktopText, &why);
    } else {
      HubNodes::Node node;
      node.id = id->text().trimmed();
      node.name = name->text();
      node.url = QUrl(url->text().trimmed());
      node.key = key->text();
      node.desktop = QUrl(desktopText);
      done = HubNodes::Add(node, &why);
    }
    if (done) {
      return true;
    }
    QMessageBox::warning(parent, QObject::tr("Machines"), why);
  }
}

namespace {

// What a machine's /system says, in the words the web page's cards use (H7).
QString machineWhen(const QString &iso) {
  const QDateTime at = QDateTime::fromString(iso, Qt::ISODate);
  return at.isValid() ? QLocale().toString(at.toLocalTime(), QLocale::ShortFormat) : iso;
}

QString machineState(const QJsonObject &s) {
  const int moving = s.value(QStringLiteral("transferring")).toInt();
  const int running = s.value(QStringLiteral("runningJobs")).toInt();
  QStringList parts;
  parts << (moving ? QObject::tr("%1 moving · %2/s")
                         .arg(moving)
                         .arg(FormatBytes(qint64(s.value(QStringLiteral("speed")).toDouble())))
                   : running ? QObject::tr("%1 running").arg(running)
                             : QObject::tr("idle"));
  const int queued = s.value(QStringLiteral("queued")).toInt();
  if (queued) {
    parts << (s.value(QStringLiteral("queueRunning")).toBool()
                  ? QObject::tr("%1 queued").arg(queued)
                  : QObject::tr("%1 queued (paused)").arg(queued));
  }
  if (!s.value(QStringLiteral("schedulerRunning")).toBool(true)) {
    parts << QObject::tr("scheduler paused");
  }
  return QObject::tr("online · %1").arg(parts.join(QStringLiteral(" · ")));
}

// Empty when there is none -- or when the machine is too old to say.
QString machineFailed(const QJsonObject &s) {
  const QJsonObject f = s.value(QStringLiteral("lastFailed")).toObject();
  if (f.isEmpty()) {
    return QString();
  }
  QString what = f.value(QStringLiteral("taskName")).toString();
  if (what.isEmpty()) {
    what = f.value(QStringLiteral("info")).toString();
  }
  return QObject::tr("failed: %1 · %2")
      .arg(what.isEmpty() ? QObject::tr("a run") : what,
           machineWhen(f.value(QStringLiteral("finishedAt")).toString()));
}

QString machineNext(const QJsonObject &s) {
  const QJsonObject n = s.value(QStringLiteral("nextRun")).toObject();
  if (n.isEmpty()) {
    return QString();
  }
  QString what = n.value(QStringLiteral("name")).toString();
  if (what.isEmpty()) {
    what = n.value(QStringLiteral("taskName")).toString();
  }
  QString words = QObject::tr("next: %1 · %2")
                      .arg(what.isEmpty() ? QObject::tr("a schedule") : what,
                           machineWhen(n.value(QStringLiteral("at")).toString()));
  if (!s.value(QStringLiteral("schedulerRunning")).toBool(true)) {
    words += QObject::tr(" (scheduler paused)");
  }
  return words;
}

// Every machine that answered, added up (H7).
struct MachineTally {
  int asked = 0;
  int answered = 0;
  int online = 0;
  int moving = 0;
  int failed = 0;
  double speed = 0;
  void add(const QJsonObject &s) {
    ++online;
    moving += s.value(QStringLiteral("transferring")).toInt();
    speed += s.value(QStringLiteral("speed")).toDouble();
    if (s.value(QStringLiteral("lastFailed")).isObject()) {
      ++failed;
    }
  }
  QString words() const {
    QStringList parts;
    parts << QObject::tr("%1 of %2 online").arg(online).arg(asked);
    parts << (moving ? QObject::tr("%1 moving · %2/s all together")
                           .arg(moving)
                           .arg(FormatBytes(qint64(speed)))
                     : QObject::tr("nothing moving"));
    const int off = answered - online;
    if (off) {
      parts << QObject::tr("%1 offline").arg(off);
    }
    if (answered < asked) {
      parts << QObject::tr("asking %1 more…").arg(asked - answered);
    }
    if (failed) {
      parts << QObject::tr("%1 with a failed run").arg(failed);
    }
    return parts.join(QStringLiteral(" · "));
  }
};

} // namespace

void PreferencesDialog::addMachinesTab() {
  auto *page = new QWidget(this);
  auto *layout = new QVBoxLayout(page);
  auto *about = new QLabel(
      tr("Other machines running Rclone Browser, opened from this one's web page with its "
         "sign-in, at /n/<id>/. Each keeps its own transfers, files and history; this one only "
         "hands its page on. Changes here are kept at once."),
      page);
  about->setWordWrap(true);
  layout->addWidget(about);

  auto *table = new QTableWidget(0, 5, page);
  table->setObjectName(QStringLiteral("machines"));
  table->setHorizontalHeaderLabels(
      {tr("Machine"), tr("Address"), tr("Now"), tr("Last failed"), tr("Next run")});
  table->horizontalHeader()->setStretchLastSection(true);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->verticalHeader()->hide();
  layout->addWidget(table);

  // This machine and all of them together, as the top of the web page's
  // Machines tab says it (H7, H8).
  auto *total = new QLabel(page);
  total->setObjectName(QStringLiteral("machinesTotal"));
  total->setWordWrap(true);
  total->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(total);

  auto *row = new QHBoxLayout();
  auto button = [&](const QString &name, const QString &text) {
    auto *b = new QPushButton(text, page);
    b->setObjectName(name);
    row->addWidget(b);
    return b;
  };
  QPushButton *add = button(QStringLiteral("addMachine"), tr("Add…"));
  QPushButton *change = button(QStringLiteral("changeMachine"), tr("Change…"));
  QPushButton *remove = button(QStringLiteral("removeMachine"), tr("Remove"));
  QPushButton *test = button(QStringLiteral("testMachine"), tr("Test"));
  QPushButton *open = button(QStringLiteral("openMachine"), tr("Open in browser"));
  QPushButton *openDesktop = button(QStringLiteral("openMachineDesktop"), tr("Open desktop"));
  row->addStretch();
  layout->addLayout(row);

  auto chosen = [table]() {
    const int at = table->currentRow();
    return at < 0 || !table->item(at, 0) ? QString() : table->item(at, 0)->data(Qt::UserRole).toString();
  };
  auto fill = [table]() {
    const QString was = table->currentRow() < 0 || !table->item(table->currentRow(), 0)
                            ? QString()
                            : table->item(table->currentRow(), 0)->data(Qt::UserRole).toString();
    table->setRowCount(0);
    for (const HubNodes::Node &node : HubNodes::List()) {
      const int at = table->rowCount();
      table->insertRow(at);
      auto *name = new QTableWidgetItem(node.name);
      name->setData(Qt::UserRole, node.id);
      table->setItem(at, 0, name);
      table->setItem(at, 1, new QTableWidgetItem(node.url.toString()));
      for (int column = 2; column < table->columnCount(); ++column) {
        table->setItem(at, column, new QTableWidgetItem(QString()));
      }
      if (node.id == was) {
        table->setCurrentCell(at, 0);
      }
    }
    table->resizeColumnsToContents();
  };
  auto enable = [=]() {
    const bool one = !chosen().isEmpty();
    change->setEnabled(one);
    remove->setEnabled(one);
    test->setEnabled(one);
    open->setEnabled(one && ApiServer::instance().isListening());
    // Straight to its address: this window is on the hub itself, which
    // reaches the machine directly, so it needs no pass from its own door.
    HubNodes::Node node;
    openDesktop->setEnabled(one && HubNodes::Find(chosen(), &node) && !node.desktop.isEmpty());
    open->setToolTip(ApiServer::instance().isListening()
                         ? QString()
                         : tr("This machine's web page is off (Preferences → Web page)."));
  };
  fill();
  enable();
  connect(table, &QTableWidget::itemSelectionChanged, this, enable);

  // Each machine asked for its /system -- this one straight from the core,
  // the others through HubNodes::Test with their keys -- when the tab is
  // shown and every ten seconds while it is. Each fills its row as it
  // answers; one that is off does not hold up the rest.
  auto refresh = [table, total]() {
    auto tally = std::make_shared<MachineTally>();
    const QJsonObject here = ApiServer::systemSummary();
    tally->add(here);
    QStringList hereWords{machineState(here)};
    for (const QString &more : {machineFailed(here), machineNext(here)}) {
      if (!more.isEmpty()) {
        hereWords << more;
      }
    }
    const QString hereLine = QObject::tr("This machine: %1").arg(hereWords.join(QStringLiteral(" · ")));
    const QList<HubNodes::Node> nodes = HubNodes::List();
    tally->asked = int(nodes.size()) + 1;
    tally->answered = 1;
    QPointer<QLabel> heldTotal(total);
    auto show = [tally, hereLine, heldTotal]() {
      if (heldTotal) {
        heldTotal->setText(hereLine + QLatin1Char('\n') +
                           QObject::tr("All together: %1").arg(tally->words()));
      }
    };
    show();
    QPointer<QTableWidget> held(table);
    for (const HubNodes::Node &node : nodes) {
      const QString id = node.id;
      HubNodes::Test(id, table, [held, id, tally, show](int, const QString &why,
                                                       const QJsonObject &system) {
        ++tally->answered;
        if (why.isEmpty()) {
          tally->add(system);
        }
        show();
        if (!held) {
          return;
        }
        for (int r = 0; r < held->rowCount(); ++r) {
          if (held->item(r, 0)->data(Qt::UserRole).toString() != id) {
            continue;
          }
          held->item(r, 2)->setText(why.isEmpty() ? machineState(system)
                                                  : QObject::tr("offline · %1").arg(why));
          held->item(r, 3)->setText(why.isEmpty() ? machineFailed(system) : QString());
          held->item(r, 3)->setForeground(QColor(Qt::red));
          held->item(r, 4)->setText(why.isEmpty() ? machineNext(system) : QString());
        }
        held->resizeColumnsToContents();
      });
    }
  };
  auto *every = new QTimer(page);
  every->setObjectName(QStringLiteral("machinesEvery"));
  every->setInterval(10000);
  connect(every, &QTimer::timeout, page, [page, refresh]() {
    if (page->isVisible()) {
      refresh();
    }
  });
  every->start();
  connect(ui.tabWidget, &QTabWidget::currentChanged, page, [this, page, refresh]() {
    if (ui.tabWidget->currentWidget() == page) {
      refresh();
    }
  });

  connect(add, &QPushButton::clicked, this, [=]() {
    if (askForMachine(this, nullptr)) {
      fill();
      enable();
    }
  });
  connect(change, &QPushButton::clicked, this, [=]() {
    HubNodes::Node node;
    if (HubNodes::Find(chosen(), &node) && askForMachine(this, &node)) {
      fill();
      enable();
    }
  });
  connect(remove, &QPushButton::clicked, this, [=]() {
    HubNodes::Node node;
    if (!HubNodes::Find(chosen(), &node)) {
      return;
    }
    if (QMessageBox::question(this, tr("Machines"),
                              tr("Stop reaching \"%1\" from here?\n\nIts address and key are "
                                 "forgotten here. Nothing on that machine changes.")
                                  .arg(node.name)) != QMessageBox::Yes) {
      return;
    }
    HubNodes::Remove(node.id);
    fill();
    enable();
  });
  connect(test, &QPushButton::clicked, this, [=]() {
    const QString id = chosen();
    const int at = table->currentRow();
    table->item(at, 2)->setText(tr("asking…"));
    QPointer<QTableWidget> held(table);
    HubNodes::Test(id, table, [held, id](int, const QString &why, const QJsonObject &system) {
      if (!held) {
        return;
      }
      for (int r = 0; r < held->rowCount(); ++r) {
        if (held->item(r, 0)->data(Qt::UserRole).toString() == id) {
          held->item(r, 2)->setText(
              why.isEmpty() ? QObject::tr("%1 · rclone %2")
                                  .arg(machineState(system),
                                       system.value(QStringLiteral("rcloneVersion")).toString())
                            : QObject::tr("offline · %1").arg(why));
          held->item(r, 3)->setText(why.isEmpty() ? machineFailed(system) : QString());
          held->item(r, 4)->setText(why.isEmpty() ? machineNext(system) : QString());
        }
      }
    });
  });
  connect(open, &QPushButton::clicked, this, [=]() {
    QDesktopServices::openUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/n/%2/")
                                       .arg(ApiServer::instance().port())
                                       .arg(chosen())));
  });

  connect(openDesktop, &QPushButton::clicked, this, [=]() {
    HubNodes::Node node;
    if (HubNodes::Find(chosen(), &node) && !node.desktop.isEmpty()) {
      QDesktopServices::openUrl(node.desktop);
    }
  });

  ui.tabWidget->addTab(page, tr("Machines"));
}

void PreferencesDialog::showDetectedRepo() {
  const QString detected =
      DetectRcloneRepo(RcloneFlagRegistry::instance().flags());

  if (detected.isEmpty()) {
    ui.repoDetected->setText(
        "<i>could not read the flags of the configured rclone</i>");
    return;
  }

  // Say how it was decided, not just what: this is read off the backends the
  // build carries, and someone comparing it against their own idea of where
  // their rclone came from deserves to know that.
  const QString why =
      detected == QStringLiteral("rclone/rclone")
          ? QStringLiteral("no fork-only backend in this build")
          : QStringLiteral("this build has the teldrive backend");

  ui.repoDetected->setText(
      QStringLiteral(
          "<a href=\"https://github.com/%1\">%1</a><br/><i>detected: %2</i>")
          .arg(detected, why));
}
