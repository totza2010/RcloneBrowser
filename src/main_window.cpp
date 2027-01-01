#include "main_window.h"
#include "api_server.h"
#include "job_options.h"
#include "app_core.h"
#include "app_settings.h"
#include "config_store.h"
#include "debug_log.h"
#include "history_widget.h"
#include "job_log.h"
#include "rclone_version.h"
#include "remote_registry.h"
#include "run_history.h"
#include "script_runner.h"
#include "scheduler_store.h"
#include "job_options_item.h"
#include "job_widget.h"
#include "list_of_job_options.h"
#include "mount_dialog.h"
#include "mount_widget.h"
#include "preferences_dialog.h"
#include "webhooks_dialog.h"
#include "backup_dialog.h"
#include "api_keys_dialog.h"
#include "folder_watches.h"
#include <QInputDialog>
#include "job_registry.h"
#include "job_stats.h"
#include "rclone_flags.h"
#include "remote_widget.h"
#include "remote_settings_dialog.h"
#include "scheduler_widget.h"
#include "stream_widget.h"
#include "transfer_dialog.h"
#include "utils.h"
#ifdef Q_OS_MACOS
#include "global.h"
#include "mac_os_notifications.h"
#include "mac_os_power_saving.h"
#include "osx_helper.h"
#endif
#include "file_dialog.h"
#include <QBuffer>
#include <QClipboard>
#include <QPixmap>
#include <QPointer>
#include <QStyleFactory>
#include <QInputDialog>
#if defined(Q_OS_WIN)
#include <windows.h>
#endif

MainWindow::MainWindow() {

  ui.setupUi(this);

  // A job that never finished still leaves a readable file, so age is the
  // only thing worth going on. Done at startup rather than on a timer: the
  // directory is small and this is the one moment nothing is writing to it.
  JobLogWriter::purgeOldLogs();

  // The history has the same problem as the logs -- it grows for ever unless
  // something trims it -- and the same answer. Done together so the rows and
  // the files they point at go at the same moment.
  RunHistory::purge(RunHistory::retentionDays(), RunHistory::retentionRows());

#ifdef Q_OS_MACOS
  // macOS power saving control object
  mMacOsPowerSaving = new MacOsPowerSaving();
#endif

  if (IsPortableMode()) {
    this->setWindowTitle("Rclone Browser - portable mode - BETA release");
  } else {
    this->setWindowTitle("Rclone Browser - BETA release");
  }

  auto settings = GetSettings();

#if !defined(Q_OS_MACOS)
  qApp->setStyle(QStyleFactory::create("Fusion"));

  bool darkMode = settings->value("Settings/darkMode").toBool();

  // enable dark mode for Windows and Linux
  if (darkMode) {

    QPalette darkPalette;
    darkPalette.setColor(QPalette::Window, QColor(53, 53, 53));
    darkPalette.setColor(QPalette::WindowText, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::WindowText,
                         QColor(127, 127, 127));
    darkPalette.setColor(QPalette::Base, QColor(42, 42, 42));
    darkPalette.setColor(QPalette::AlternateBase, QColor(66, 66, 66));
    darkPalette.setColor(QPalette::ToolTipBase, Qt::white);
    darkPalette.setColor(QPalette::ToolTipText, Qt::white);
    darkPalette.setColor(QPalette::Text, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::Text,
                         QColor(127, 127, 127));
    darkPalette.setColor(QPalette::Disabled, QPalette::Light,
                         QColor(35, 35, 35));
    darkPalette.setColor(QPalette::Dark, QColor(35, 35, 35));
    darkPalette.setColor(QPalette::Shadow, QColor(20, 20, 20));
    darkPalette.setColor(QPalette::Button, QColor(53, 53, 53));
    darkPalette.setColor(QPalette::ButtonText, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::ButtonText,
                         QColor(127, 127, 127));
    darkPalette.setColor(QPalette::BrightText, Qt::red);
    darkPalette.setColor(QPalette::Link, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::Highlight, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::Disabled, QPalette::Highlight,
                         QColor(80, 80, 80));
    darkPalette.setColor(QPalette::HighlightedText, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::HighlightedText,
                         QColor(127, 127, 127));
    qApp->setPalette(darkPalette);
    qApp->setStyleSheet("QToolTip { color: #ffffff; background-color: #2a82da; "
                        "border: 1px solid white;}");
  }

#else

  QString sysInfo = QSysInfo::productVersion();
  // enable dark mode for older macOS
  if (sysInfo == "10.9" || sysInfo == "10.10" || sysInfo == "10.11" ||
      sysInfo == "10.12" || sysInfo == "10.13") {

    qApp->setStyle(QStyleFactory::create("Fusion"));

    auto settings = GetSettings();
    bool darkMode = settings->value("Settings/darkMode").toBool();
    if (darkMode) {

      QPalette darkPalette;
      darkPalette.setColor(QPalette::Window, QColor(53, 53, 53));
      darkPalette.setColor(QPalette::WindowText, Qt::white);
      darkPalette.setColor(QPalette::Disabled, QPalette::WindowText,
                           QColor(127, 127, 127));
      darkPalette.setColor(QPalette::Base, QColor(42, 42, 42));
      darkPalette.setColor(QPalette::AlternateBase, QColor(66, 66, 66));
      darkPalette.setColor(QPalette::ToolTipBase, Qt::white);
      darkPalette.setColor(QPalette::ToolTipText, Qt::white);
      darkPalette.setColor(QPalette::Text, Qt::white);
      darkPalette.setColor(QPalette::Disabled, QPalette::Text,
                           QColor(127, 127, 127));
      darkPalette.setColor(QPalette::Disabled, QPalette::Light,
                           QColor(35, 35, 35));
      darkPalette.setColor(QPalette::Dark, QColor(35, 35, 35));
      darkPalette.setColor(QPalette::Shadow, QColor(20, 20, 20));
      darkPalette.setColor(QPalette::Button, QColor(53, 53, 53));
      darkPalette.setColor(QPalette::ButtonText, Qt::white);
      darkPalette.setColor(QPalette::Disabled, QPalette::ButtonText,
                           QColor(127, 127, 127));
      darkPalette.setColor(QPalette::BrightText, Qt::red);
      darkPalette.setColor(QPalette::Link, QColor(42, 130, 218));
      darkPalette.setColor(QPalette::Highlight, QColor(42, 130, 218));
      darkPalette.setColor(QPalette::Disabled, QPalette::Highlight,
                           QColor(80, 80, 80));
      darkPalette.setColor(QPalette::HighlightedText, Qt::white);
      darkPalette.setColor(QPalette::Disabled, QPalette::HighlightedText,
                           QColor(127, 127, 127));
      qApp->setPalette(darkPalette);
      qApp->setStyleSheet(
          "QToolTip { color: #ffffff; background-color: #2a82da; "
          "border: 1px solid white;}");
    }
  }
#endif
  mSystemTray = new QSystemTrayIcon(this);
  mSystemTray->setIcon(qApp->windowIcon());
  if (settings->contains("MainWindow/geometry")) {
    restoreGeometry(settings->value("MainWindow/geometry").toByteArray());
  }
  SetRclone(settings->value("Settings/rclone").toString());
  SetRcloneConf(settings->value("Settings/rcloneConf").toString());

  // Asked for early because two things want the answer: completion in the
  // options fields, and working out which repository to watch for rclone
  // updates. One query, both uses.
  RcloneFlagRegistry::instance().ensureLoaded();

  mAlwaysShowInTray =
      settings->value("Settings/alwaysShowInTray", false).toBool();
  mCloseToTray = settings->value("Settings/closeToTray", false).toBool();
  mNotifyFinishedTransfers =
      settings->value("Settings/notifyFinishedTransfers", true).toBool();
  mSoundNotif = settings->value("Settings/soundNotif", false).toBool();

  mSystemTray->setVisible(mAlwaysShowInTray);

  // during first run the lastUsed keys might not exist
  if (!(settings->contains("Settings/lastUsedSourceFolder"))) {
    // if lastUsedSourceFolder does not exist create new empty key
    settings->setValue("Settings/lastUsedSourceFolder", "");
  };
  if (!(settings->contains("Settings/lastUsedDestFolder"))) {
    // if lastUsedDestFolder does not exist create new empty key
    settings->setValue("Settings/lastUsedDestFolder", "");
  };
  if (!(settings->contains("Settings/defaultDownloadOptions"))) {
    // if defaultDownloadOptions does not exist create new empty key
    settings->setValue("Settings/defaultDownloadOptions", "");
  };
#ifdef Q_OS_MACOS
  // for macOS by default exclude .DS_Store files from uploads
  if (!(settings->contains("Settings/defaultUploadOptions"))) {
    // if defaultDownloadOptions does not exist create new empty key
    settings->setValue("Settings/defaultUploadOptions", "--exclude .DS_Store");
  };
#else
  if (!(settings->contains("Settings/defaultUploadOptions"))) {
    // if defaultDownloadOptions does not exist create new empty key
    settings->setValue("Settings/defaultUploadOptions", "");
  };
#endif
  if (!(settings->contains("Settings/defaultRcloneOptions"))) {
    // if defaultRcloneOptions does not exist create new empty key
    settings->setValue("Settings/defaultRcloneOptions", "--fast-list");
  };

  QString buttonStyle = settings->value("Settings/buttonStyle").toString();
  QString buttonSize = settings->value("Settings/buttonSize").toString();
  QString iconsColour = settings->value("Settings/iconsColour").toString();

  QString img_add = "";

  if (iconsColour == "white") {
    img_add = "_inv";
  }

  ui.actionRefresh->setIcon(
      QIcon(":media/images/qbutton_icons/refresh" + img_add + ".png"));
  ui.actionOpen->setIcon(
      QIcon(":media/images/qbutton_icons/open_remote" + img_add + ".png"));
  ui.actionConfig->setIcon(
      QIcon(":media/images/qbutton_icons/rclone_config" + img_add + ".png"));
  // Preferences button action is triggered via slot defined in ui file
  // as we dont want pref icon in the menu
  ui.buttonPrefs->setIcon(
      QIcon(":media/images/qbutton_icons/preferences" + img_add + ".png"));

  ui.actionStopAllTransfers->setIcon(
      QIcon(":media/images/qbutton_icons/stop" + img_add + ".png"));
  ui.actionCleanNotRunning->setIcon(
      QIcon(":media/images/qbutton_icons/purge" + img_add + ".png"));
  // triggered via slot so button text can be different than action menu
  ui.buttonSortByTime->setIcon(
      QIcon(":media/images/qbutton_icons/sortTimeZA" + img_add + ".png"));
  ui.buttonSortByStatus->setIcon(
      QIcon(":media/images/qbutton_icons/sortZA" + img_add + ".png"));

  ui.actionDryRun->setIcon(
      QIcon(":media/images/qbutton_icons/dryrun" + img_add + ".png"));
  ui.actionRun->setIcon(
      QIcon(":media/images/qbutton_icons/run" + img_add + ".png"));
  ui.actionEdit->setIcon(
      QIcon(":media/images/qbutton_icons/edit" + img_add + ".png"));
  ui.actionDelete->setIcon(
      QIcon(":media/images/qbutton_icons/purge" + img_add + ".png"));
  ui.actionStop->setIcon(
      QIcon(":media/images/qbutton_icons/stop" + img_add + ".png"));

  // triggered via slot so button text can be different than action menu
  ui.buttonAddToQueue->setIcon(
      QIcon(":media/images/qbutton_icons/addtoqueue" + img_add + ".png"));
  ui.actionAddToQueue->setIcon(
      QIcon(":media/images/qbutton_icons/addtoqueue" + img_add + ".png"));
  ui.buttonAddToScheduler->setIcon(
      QIcon(":media/images/qbutton_icons/addtoscheduler" + img_add + ".png"));
  ui.actionAddToScheduler->setIcon(
      QIcon(":media/images/qbutton_icons/addtoscheduler" + img_add + ".png"));

  ui.actionStartQueue->setIcon(
      QIcon(":media/images/qbutton_icons/run" + img_add + ".png"));
  ui.actionStopQueue->setIcon(
      QIcon(":media/images/qbutton_icons/stop" + img_add + ".png"));
  ui.actionPurgeQueue->setIcon(
      QIcon(":media/images/qbutton_icons/purge" + img_add + ".png"));
  ui.actionRemoveFromQueue->setIcon(
      QIcon(":media/images/qbutton_icons/removefromqueue" + img_add + ".png"));
  ui.actionUpQueue->setIcon(
      QIcon(":media/images/qbutton_icons/vuparrow" + img_add + ".png"));
  ui.actionDownQueue->setIcon(
      QIcon(":media/images/qbutton_icons/vdownarrow" + img_add + ".png"));

  ui.actionStartScheduler->setIcon(
      QIcon(":media/images/qbutton_icons/run" + img_add + ".png"));
  ui.actionStopScheduler->setIcon(
      QIcon(":media/images/qbutton_icons/stop" + img_add + ".png"));

  QPixmap arrowDownPixmap(":media/images/qbutton_icons/arrowdown" + img_add +
                          ".png");
  QPixmap arrowUpPixmap(":media/images/qbutton_icons/arrowup" + img_add +
                        ".png");
  QPixmap mount1Pixmap(":media/images/qbutton_icons/mount1" + img_add + ".png");

  QPixmap sortZAPixmap(":media/images/qbutton_icons/sortZA" + img_add + ".png");
  QPixmap sortAZPixmap(":media/images/qbutton_icons/sortAZ" + img_add + ".png");
  QPixmap sortTimeZAPixmap(":media/images/qbutton_icons/sortTimeZA" + img_add +
                           ".png");
  QPixmap sortTimeAZPixmap(":media/images/qbutton_icons/sortTimeAZ" + img_add +
                           ".png");

  QIcon arrowDownIcon(arrowDownPixmap);
  QIcon arrowUpIcon(arrowUpPixmap);
  QIcon mount1Icon(mount1Pixmap);
  QIcon sortZAIcon(sortZAPixmap);
  QIcon sortAZIcon(sortAZPixmap);
  QIcon sortTimeZAIcon(sortTimeZAPixmap);
  QIcon sortTimeAZIcon(sortTimeAZPixmap);

  ui.buttonDryrunTask->setDefaultAction(ui.actionDryRun);
  ui.buttonRunTask->setDefaultAction(ui.actionRun);
  ui.buttonStop->setDefaultAction(ui.actionStop);
  ui.buttonEditTask->setDefaultAction(ui.actionEdit);
  ui.buttonDeleteTask->setDefaultAction(ui.actionDelete);
  ui.buttonSortTask->setDefaultAction(ui.actionSortTask);
  ui.refresh->setDefaultAction(ui.actionRefresh);
  ui.open->setDefaultAction(ui.actionOpen);
  ui.config->setDefaultAction(ui.actionConfig);
  //  ui.buttonPrefs->setDefaultAction(ui.preferences);
  ui.buttonStopAllJobs->setDefaultAction(ui.actionStopAllTransfers);
  ui.buttonCleanNotRunning->setDefaultAction(ui.actionCleanNotRunning);
  // ui.buttonAddToQueue->setDefaultAction(ui.actionAddToQueue);
  ui.buttonStartQueue->setDefaultAction(ui.actionStartQueue);
  ui.buttonStopQueue->setDefaultAction(ui.actionStopQueue);
  ui.buttonPurgeQueue->setDefaultAction(ui.actionPurgeQueue);
  ui.buttonRemoveFromQueue->setDefaultAction(ui.actionRemoveFromQueue);
  ui.buttonDownQueue->setDefaultAction(ui.actionDownQueue);
  ui.buttonUpQueue->setDefaultAction(ui.actionUpQueue);
  ui.buttonStartScheduler->setDefaultAction(ui.actionStartScheduler);
  ui.buttonStopScheduler->setDefaultAction(ui.actionStopScheduler);

  // overwrite button text, we want different menu name and different conextual
  // menu
  ui.buttonPrefs->setText("Prefs");
  ui.buttonAddToQueue->setText("Add");
  ui.buttonAddToScheduler->setText("Add");

  // open remote should be not active when there is
  // no foucs on any e.g. after start
  ui.open->setEnabled(false);

  // jobs buttons inactive after start
  ui.buttonStopAllJobs->setEnabled(false);
  ui.buttonCleanNotRunning->setEnabled(false);
  ui.buttonSortByTime->setEnabled(false);
  ui.buttonSortByStatus->setEnabled(false);

  int icon_w = 16;
  int icon_h = 16;
  //  int button_width = 32;

  if (buttonSize == "0") {
    icon_w = 24;
  }
  if (buttonSize == "1") {
    icon_w = 32;
  }
  if (buttonSize == "2") {
    icon_w = 48;
  }
  if (buttonSize == "3") {
    icon_w = 72;
  }
  if (buttonSize == "4") {
    icon_w = 96;
  }
  icon_h = icon_w;
  int button_width = 61;

  if (buttonStyle == "textandicon") {

    ui.buttonDryrunTask->setIconSize(QSize(icon_w, icon_h));
    ui.buttonRunTask->setIconSize(QSize(icon_w, icon_h));
    ui.buttonEditTask->setIconSize(QSize(icon_w, icon_h));
    ui.buttonDeleteTask->setIconSize(QSize(icon_w, icon_h));
    ui.buttonSortTask->setIconSize(QSize(icon_w, icon_h));
    ui.buttonPrefs->setIconSize(QSize(icon_w, icon_h));
    ui.refresh->setIconSize(QSize(icon_w, icon_h));
    ui.open->setIconSize(QSize(icon_w, icon_h));
    ui.config->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStopAllJobs->setIconSize(QSize(icon_w, icon_h));
    ui.buttonCleanNotRunning->setIconSize(QSize(icon_w, icon_h));
    ui.buttonAddToQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStartQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStopQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonPurgeQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonRemoveFromQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonDownQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonUpQueue->setIconSize(QSize(icon_w, icon_h));

    ui.buttonDryrunTask->setMinimumWidth(button_width);
    ui.buttonRunTask->setMinimumWidth(button_width);
    ui.buttonEditTask->setMinimumWidth(button_width);
    ui.buttonDeleteTask->setMinimumWidth(button_width);
    ui.buttonSortTask->setMinimumWidth(button_width);
    ui.buttonPrefs->setMinimumWidth(button_width);
    ui.refresh->setMinimumWidth(button_width);
    ui.open->setMinimumWidth(button_width);
    ui.config->setMinimumWidth(button_width);
    ui.buttonStopAllJobs->setMinimumWidth(button_width);
    ui.buttonCleanNotRunning->setMinimumWidth(button_width);
    ui.buttonAddToQueue->setMinimumWidth(button_width);
    ui.buttonStartQueue->setMinimumWidth(button_width);
    ui.buttonStopQueue->setMinimumWidth(button_width);
    ui.buttonPurgeQueue->setMinimumWidth(button_width);
    ui.buttonRemoveFromQueue->setMinimumWidth(button_width);
    ui.buttonDownQueue->setMinimumWidth(button_width);

    ui.buttonUpQueue->setIconSize(QSize(icon_w, icon_h));
    ui.buttonUpQueue->setMinimumWidth(button_width);
    ui.buttonStop->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStop->setMinimumWidth(button_width);
    ui.buttonAddToScheduler->setIconSize(QSize(icon_w, icon_h));
    ui.buttonAddToScheduler->setMinimumWidth(button_width);
    ui.buttonStopScheduler->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStopScheduler->setMinimumWidth(button_width);
    ui.buttonStartScheduler->setIconSize(QSize(icon_w, icon_h));
    ui.buttonStartScheduler->setMinimumWidth(button_width);
    ui.buttonSortByTime->setIconSize(QSize(icon_w, icon_h));
    ui.buttonSortByTime->setMinimumWidth(button_width);
    ui.buttonSortByStatus->setIconSize(QSize(icon_w, icon_h));
    ui.buttonSortByStatus->setMinimumWidth(button_width);

  } else {
    if (buttonStyle == "textonly") {
      ui.buttonDryrunTask->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonRunTask->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonEditTask->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonDeleteTask->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonSortTask->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonPrefs->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.refresh->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.open->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.config->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStopAllJobs->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonCleanNotRunning->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonAddToQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStartQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStopQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonPurgeQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonRemoveFromQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonDownQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);

      ui.buttonDryrunTask->setMinimumWidth(button_width);
      ui.buttonRunTask->setMinimumWidth(button_width);
      ui.buttonEditTask->setMinimumWidth(button_width);
      ui.buttonDeleteTask->setMinimumWidth(button_width);
      ui.buttonSortTask->setMinimumWidth(button_width);
      ui.buttonPrefs->setMinimumWidth(button_width);
      ui.refresh->setMinimumWidth(button_width);
      ui.open->setMinimumWidth(button_width);
      ui.config->setMinimumWidth(button_width);
      ui.buttonStopAllJobs->setMinimumWidth(button_width);
      ui.buttonCleanNotRunning->setMinimumWidth(button_width);
      ui.buttonAddToQueue->setMinimumWidth(button_width);
      ui.buttonStartQueue->setMinimumWidth(button_width);
      ui.buttonStopQueue->setMinimumWidth(button_width);
      ui.buttonPurgeQueue->setMinimumWidth(button_width);
      ui.buttonRemoveFromQueue->setMinimumWidth(button_width);
      ui.buttonDownQueue->setMinimumWidth(button_width);
      ui.buttonUpQueue->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonUpQueue->setMinimumWidth(button_width);
      ui.buttonStop->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStop->setMinimumWidth(button_width);
      ui.buttonAddToScheduler->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonAddToScheduler->setMinimumWidth(button_width);
      ui.buttonStopScheduler->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStopScheduler->setMinimumWidth(button_width);
      ui.buttonStartScheduler->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonStartScheduler->setMinimumWidth(button_width);
      ui.buttonSortByTime->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonSortByTime->setMinimumWidth(button_width);
      ui.buttonSortByStatus->setToolButtonStyle(Qt::ToolButtonTextOnly);
      ui.buttonSortByStatus->setMinimumWidth(button_width);

    } else {
      // button style - icononly
      ui.buttonDryrunTask->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonDryrunTask->setIconSize(QSize(icon_w, icon_h));
      ui.buttonRunTask->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonRunTask->setIconSize(QSize(icon_w, icon_h));
      ui.buttonEditTask->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonEditTask->setIconSize(QSize(icon_w, icon_h));
      ui.buttonDeleteTask->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonDeleteTask->setIconSize(QSize(icon_w, icon_h));
      ui.buttonSortTask->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonSortTask->setIconSize(QSize(icon_w, icon_h));
      ui.buttonPrefs->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonPrefs->setIconSize(QSize(icon_w, icon_h));
      ui.refresh->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.refresh->setIconSize(QSize(icon_w, icon_h));
      ui.open->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.open->setIconSize(QSize(icon_w, icon_h));
      ui.config->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.config->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStopAllJobs->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStopAllJobs->setIconSize(QSize(icon_w, icon_h));
      ui.buttonCleanNotRunning->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonCleanNotRunning->setIconSize(QSize(icon_w, icon_h));
      ui.buttonAddToQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonAddToQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStartQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStartQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStopQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStopQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonPurgeQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonPurgeQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonRemoveFromQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonRemoveFromQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonDownQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonDownQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonUpQueue->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonUpQueue->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStop->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStop->setIconSize(QSize(icon_w, icon_h));
      ui.buttonAddToScheduler->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonAddToScheduler->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStopScheduler->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStopScheduler->setIconSize(QSize(icon_w, icon_h));
      ui.buttonStartScheduler->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonStartScheduler->setIconSize(QSize(icon_w, icon_h));
      ui.buttonSortByTime->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonSortByTime->setIconSize(QSize(icon_w, icon_h));
      ui.buttonSortByStatus->setToolButtonStyle(Qt::ToolButtonIconOnly);
      ui.buttonSortByStatus->setIconSize(QSize(icon_w, icon_h));
    }
  }

  // initial sortByTime
  ui.buttonSortByStatus->setStyleSheet("QToolButton {border: 0;}");

  // layout spacers - otherwise layout of different tabs differ due to checkbox
  // on queue tab
  ui.layoutcontrol1->hide();
  ui.layoutcontrol2->hide();
  ui.layoutcontrol3->hide();
  ui.layoutcontrol1_sch->hide();
  ui.layoutcontrol1_queue->hide();

  // statusTips
  ui.actionRefresh->setStatusTip("Refresh remotes view");
  ui.actionConfig->setStatusTip("rclone config");
  ui.actionOpen->setStatusTip("Open remote");
  ui.preferences->setStatusTip("Rclone Browser preferences (ALT-p)");

  ui.actionStopAllTransfers->setStatusTip("Stop all running transfer jobs");
  ui.actionCleanNotRunning->setStatusTip("Remove all not running jobs");

  ui.actionDryRun->setStatusTip("Dry Run all selected tasks at once");
  ui.actionRun->setStatusTip("Run all selected tasks at once");
  ui.actionStop->setStatusTip("Stop all selected tasks");

  ui.actionEdit->setStatusTip("Edit selected task");
  // Both reasons, because the button is greyed out for either and naming
  // only one of them makes the other look like a fault.
  ui.actionDelete->setStatusTip(
      "Delete selected tasks - a task cannot be deleted while it is running "
      "or while a schedule points at it.");

  ui.actionAddToQueue->setStatusTip("Add selected transfer tasks to the queue");
  ui.actionAddToScheduler->setStatusTip(
      "Add selected transfer tasks to the scheduler");
  ui.actionSortTask->setStatusTip("Sort tasks by name");

  ui.actionStartQueue->setStatusTip(
      "Start actively processing items from the queue");
  ui.actionStopQueue->setStatusTip(
      "Stop the queue processing. Active task will be cancelled.");
  ui.actionUpQueue->setStatusTip("Move task up in the queue");
  ui.actionDownQueue->setStatusTip("Move task down in the queue");
  ui.actionRemoveFromQueue->setStatusTip("Remove from the queue");
  ui.actionPurgeQueue->setStatusTip(
      "Remove all not running tasks from the queue");

  ui.buttonStopScheduler->setStatusTip("Stop scheduler");
  ui.buttonStartScheduler->setStatusTip(
      "Start all previously active schedulers");

  ui.buttonStopAllJobs->setEnabled(false);
  ui.buttonCleanNotRunning->setEnabled(false);

  // The words; setQueueButtons() decides which of the two is showing.
  ui.labelQueueInfoStop->setText("Queue is not running.");
  ui.labelQueueInfoStart->setText("Queue is running.");
  setQueueButtons();

  // The words; refreshSchedulerView() decides which of the two is showing,
  // and writes the tab. Starting from a hard-coded "(0)>>(0)" meant the tab
  // claimed the scheduler was running before anything had read the setting.
  ui.labelSchedulerInfoStart->setText("Scheduler is running.");
  ui.labelSchedulerInfoStop->setText("Scheduler is not running.");
  refreshSchedulerView();

  // The page's webhooks, here too: File, just below Preferences.
  {
    QAction *webhooks = new QAction("Webhooks…", this);
    webhooks->setStatusTip("Addresses told when a job ends");
    const QList<QAction *> fileMenu = ui.menuFile->actions();
    ui.menuFile->insertAction(fileMenu.value(fileMenu.indexOf(ui.preferences) + 1),
                              webhooks);
    QObject::connect(webhooks, &QAction::triggered, this, [this]() {
      WebhooksDialog dialog(this);
      dialog.exec();
    });

    // And the page's keys for other programs.
    QAction *keys = new QAction("API keys…", this);
    keys->setStatusTip("Keys for other programs, each with its own level");
    ui.menuFile->insertAction(fileMenu.value(fileMenu.indexOf(ui.preferences) + 1),
                              keys);
    QObject::connect(keys, &QAction::triggered, this, [this]() {
      ApiKeysDialog dialog(this);
      dialog.exec();
    });

    // And the page's New backup: a task and its schedule in one go.
    QAction *backup = new QAction("New backup…", this);
    backup->setStatusTip("A folder to a remote, on a schedule");
    ui.menuFile->insertAction(webhooks, backup);
    QObject::connect(backup, &QAction::triggered, this, [this]() {
      BackupDialog dialog(this);
      dialog.exec();
    });
  }

  QObject::connect(ui.preferences, &QAction::triggered, this, [=]() {
    PreferencesDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted) {
      auto settings = GetSettings();
      settings->setValue("Settings/rclone", dialog.getRclone().trimmed());
      settings->setValue("Settings/rcloneConf",
                         dialog.getRcloneConf().trimmed());
      settings->setValue("Settings/stream", dialog.getStream());
      settings->setValue("Settings/mount", dialog.getMount());
      settings->setValue("Settings/defaultDownloadDir",
                         dialog.getDefaultDownloadDir().trimmed());
      settings->setValue("Settings/defaultUploadDir",
                         dialog.getDefaultUploadDir().trimmed());
      settings->setValue("Settings/defaultDownloadOptions",
                         dialog.getDefaultDownloadOptions().trimmed());
      settings->setValue("Settings/defaultUploadOptions",
                         dialog.getDefaultUploadOptions().trimmed());
      settings->setValue("Settings/defaultRcloneOptions",
                         dialog.getDefaultRcloneOptions().trimmed());

      settings->setValue("Settings/checkRcloneBrowserUpdates",
                         dialog.getCheckRcloneBrowserUpdates());
      settings->setValue("Settings/checkRcloneUpdates",
                         dialog.getCheckRcloneUpdates());

      settings->setValue("Settings/alwaysShowInTray",
                         dialog.getAlwaysShowInTray());
      settings->setValue("Settings/closeToTray", dialog.getCloseToTray());
      settings->setValue("Settings/startMinimisedToTray",
                         dialog.getStartMinimisedToTray());

      settings->setValue("Settings/notifyFinishedTransfers",
                         dialog.getNotifyFinishedTransfers());
      settings->setValue("Settings/soundNotif", dialog.getSoundNotif());

      settings->setValue("Settings/showFolderIcons",
                         dialog.getShowFolderIcons());
      settings->setValue("Settings/showFileIcons", dialog.getShowFileIcons());
      settings->setValue("Settings/rowColors", dialog.getRowColors());
      settings->setValue("Settings/showHidden", dialog.getShowHidden());

      settings->setValue("Settings/darkMode", dialog.getDarkMode());
      settings->setValue("Settings/rememberLastOptions",
                         dialog.getRememberLastOptions());

      settings->setValue("Settings/buttonStyle",
                         dialog.getButtonStyle().trimmed());
      settings->setValue("Settings/iconsLayout",
                         dialog.getIconsLayout().trimmed());
      settings->setValue("Settings/iconsColour",
                         dialog.getIconsColour().trimmed());

      settings->setValue("Settings/fontSize", dialog.getFontSize().trimmed());
      settings->setValue("Settings/buttonSize",
                         dialog.getButtonSize().trimmed());
      settings->setValue("Settings/iconSize", dialog.getIconSize().trimmed());

      settings->setValue("Settings/useProxy", dialog.getUseProxy());
      settings->setValue("Settings/http_proxy",
                         dialog.getHttpProxy().trimmed());
      settings->setValue("Settings/https_proxy",
                         dialog.getHttpsProxy().trimmed());
      settings->setValue("Settings/no_proxy", dialog.getNoProxy().trimmed());

      // The sizes first, so that switching the log on picks them up rather
      // than opening its files under the old ones.
      settings->setValue("Settings/jobFinishedScriptWhen",
                         dialog.getJobFinishedScriptWhen());

      settings->setValue("Settings/logMaxFileKb", dialog.getLogMaxFileKb());
      settings->setValue("Settings/logKeepFiles", dialog.getLogKeepFiles());
      DebugLog::setEnabledForNextRun(dialog.getDebugLog());

      settings->setValue("Settings/preemptiveLoading",
                         dialog.getPreemptiveLoading());
      settings->setValue("Settings/preemptiveLoadingLevel",
                         dialog.getPreemptiveLoadingLevel().trimmed());

      settings->setValue("Settings/queueScript",
                         dialog.getQueueScript().trimmed());
      settings->setValue("Settings/transferOnScript",
                         dialog.getTransferOnScript().trimmed());
      settings->setValue("Settings/transferOffScript",
                         dialog.getTransferOffScript().trimmed());

      settings->setValue("Settings/queueScriptRun", dialog.getQueueScriptRun());
      settings->setValue("Settings/jobStartScriptRun",
                         dialog.getJobStartScriptRun());
      settings->setValue("Settings/jobLastFinishedScriptRun",
                         dialog.getJobLastFinishedScriptRun());

      // Settings/queueRcloneRepo and Settings/queueRcloneRepoUse are no longer
      // written: which repository to watch is worked out from the binary now
      // (DetectRcloneRepo). Any value left over from an earlier version is
      // simply not read.

      SetRclone(dialog.getRclone());
      SetRcloneConf(dialog.getRcloneConf());
      // A different binary accepts a different set of flags, and may well be
      // from a different repository -- switching between a mainline and a
      // teldrive build is the whole reason that field exists -- so both the
      // completion list and the detected repository have to be asked again.
      RcloneFlagRegistry::instance().invalidate();
      RcloneFlagRegistry::instance().ensureLoaded();
      mFirstTime = true;
      rcloneGetVersion();

      mAlwaysShowInTray = dialog.getAlwaysShowInTray();
      mCloseToTray = dialog.getCloseToTray();
      mNotifyFinishedTransfers = dialog.getNotifyFinishedTransfers();
      mSoundNotif = dialog.getSoundNotif();

      mSystemTray->setVisible(mAlwaysShowInTray);
    }
  });

  // intercept tab closure
  MainWindow::connect(ui.tabs, SIGNAL(tabCloseRequested(int)), this,
                      SLOT(slotCloseTab(int)));

  QObject::connect(ui.quit, &QAction::triggered, this, [=]() {
    mCloseToTray = false;
    close();
  });

  // A picture of this window for a hub's front page (GET /api/v1/screen).
  // The window only, never the rest of the screen: it is what the card is
  // about, and the rest is nobody's business. Rendered from the widgets, so a
  // minimised or covered window still gives its picture.
  {
    QPointer<MainWindow> self(this);
    ApiServer::setScreenGrab([self]() -> QByteArray {
      if (!self) {
        return QByteArray();
      }
      QPixmap picture = self->grab();
      if (picture.isNull()) {
        return QByteArray();
      }
      if (picture.width() > 640) {
        picture = picture.scaledToWidth(640, Qt::SmoothTransformation);
      }
      QByteArray bytes;
      QBuffer buffer(&bytes);
      buffer.open(QIODevice::WriteOnly);
      // PNG where this Qt has no JPEG plugin: bigger, still a picture.
      if (!picture.save(&buffer, "JPG", 70)) {
        bytes.clear();
        buffer.seek(0);
        picture.save(&buffer, "PNG");
      }
      return bytes;
    });
  }

  // The page that shows what this window shows. Offered here because the
  // address and the token are otherwise printed only by the daemon, and a
  // window prints nothing.
  auto *openWeb = new QAction(tr("Open &web interface..."), this);
  ui.menuHelp->insertAction(ui.openLogFolder, openWeb);
  QObject::connect(openWeb, &QAction::triggered, this, [=]() {
    if (!ApiServer::instance().isListening()) {
      // Said with the reason it gave, rather than opening a browser at an
      // address nothing is listening on -- and with a way to try again now.
      const QString why = qApp->property("apiProblem").toString();
      QMessageBox box(this);
      box.setWindowTitle("Rclone Browser");
      box.setIcon(QMessageBox::Warning);
      box.setText("The web interface is not running.");
      box.setInformativeText(
          (why.isEmpty() ? QString("It could not start.")
                         : QString("It could not start: %1.").arg(why)) +
          (qApp->property("apiRetrying").toBool()
               ? QString("\n\nIt is tried again every 15 seconds.")
               : QString()) +
          QString("\n\nMost often its port (19999 unless set) was in use "
                  "-- another copy of the program, still closing."));
      QPushButton *now = box.addButton(tr("Try now"), QMessageBox::AcceptRole);
      box.addButton(QMessageBox::Close);
      box.exec();
      if (box.clickedButton() != now) {
        return;
      }
      const quint16 port = quint16(
          GetSettings()->value("Settings/apiPort", 19999).toUInt());
      QString error;
      if (!ApiServer::instance().start(
              GetSettings()
                  ->value("Settings/apiAddress", QStringLiteral("127.0.0.1"))
                  .toString(),
              port, &error)) {
        qApp->setProperty("apiProblem", error);
        QMessageBox::warning(this, "Rclone Browser",
                             QString("It still could not start: %1").arg(error));
        return;
      }
      qApp->setProperty("apiProblem", QString());
      statusBar()->showMessage(
          QString("The web page is available at http://127.0.0.1:%1/")
              .arg(ApiServer::instance().port()),
          20000);
    }

    // Always the loopback address: whoever is looking at this window is on
    // the machine it runs on, whatever the server is also listening to.
    const QString url = QStringLiteral("http://127.0.0.1:%1/")
                            .arg(ApiServer::instance().port());

    QMessageBox box(this);
    box.setWindowTitle("Rclone Browser");
    box.setIcon(QMessageBox::Information);
    box.setText(QString("The web interface is at\n%1").arg(url));
    box.setInformativeText(
        "It asks for the administrator password if one has been set, and "
        "for the token otherwise.");
    QPushButton *open = box.addButton(tr("Open in browser"),
                                      QMessageBox::AcceptRole);
    QPushButton *copy = box.addButton(tr("Copy token"),
                                      QMessageBox::ActionRole);
    box.addButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == open) {
      QDesktopServices::openUrl(QUrl(url));
    } else if (box.clickedButton() == copy) {
      QGuiApplication::clipboard()->setText(ApiServer::token());
    }
  });

  QObject::connect(ui.openLogFolder, &QAction::triggered, this, [=]() {
    const QString dir = JobLogWriter::logDir();
    // The folder is only created when the first job writes something, so a
    // fresh installation would otherwise open nothing at all.
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
  });

  QObject::connect(ui.about, &QAction::triggered, this, [=]() {
    QMessageBox::about(
        this, "Rclone Browser",
        QString(
            R"(
            <div style="text-align:center; font-family:Segoe UI, sans-serif;">
                <h2 style="margin-bottom:5px;">Rclone Browser</h2>
                <p style="font-size:12pt; color:gray;">GUI for rclone, v)" RCLONE_BROWSER_VERSION R"(</p>
                <hr style="margin:10px 0;" />

                <p>Copyright &copy; 2019–2025 
                    <a href="https://github.com/totza2010/RcloneBrowser/blob/master/LICENSE">
                        totza2010
                    </a>
                </p>

                <p>Current development and maintenance:<br />
                    <a href="https://github.com/totza2010/RcloneBrowser">
                        https://github.com/totza2010/RcloneBrowser
                    </a>
                </p>

                <p>New features and fixes by:<br />
                    <a href="https://github.com/totza2010/RcloneBrowser/graphs/contributors">
                        Contributors
                    </a>
                </p>

                <p>Original version by:<br />
                    <a href="https://mmozeiko.github.io/RcloneBrowser">
                        Martins Mozeiko
                    </a>
                </p>
            </div>
            )"
        ));
  });
  QObject::connect(ui.aboutQt, &QAction::triggered, qApp,
                   &QApplication::aboutQt);

  QObject::connect(ui.remotes, &QListWidget::currentItemChanged, this, [=]() {
    if (ui.remotes->selectedItems().empty()) {
      ui.open->setEnabled(false);
    } else {
      ui.open->setEnabled(true);
    }
  });

  QObject::connect(ui.remotes, &QListWidget::itemSelectionChanged, this, [=]() {
    if (ui.remotes->selectedItems().empty()) {
      ui.open->setEnabled(false);
    } else {
      ui.open->setEnabled(true);
    }
  });

  QObject::connect(ui.remotes, &QListWidget::itemChanged, this, [=]() {
    if (ui.remotes->selectedItems().empty()) {
      ui.open->setEnabled(false);
    } else {
      ui.open->setEnabled(true);
    }
  });

  QObject::connect(ui.remotes, &QListWidget::itemClicked, this, [=]() {
    if (ui.remotes->selectedItems().empty()) {
      ui.open->setEnabled(false);
    } else {
      ui.open->setEnabled(true);
    }
  });

  QObject::connect(ui.remotes, &QListWidget::itemActivated, ui.open,
                   &QPushButton::clicked);

  QObject::connect(ui.config, &QPushButton::clicked, this,
                   &MainWindow::rcloneConfig);

  // A remote's settings, in the window as on the page: made, seen, changed,
  // renamed and deleted through the same core (RemoteSettingsDialog). The
  // Config button still opens "rclone config" in a terminal when clicked;
  // its menu, and a right-click on the remotes, offer the rest.
  const auto openSettings = [this](const QString &remote) {
    RemoteSettingsDialog dialog(remote, this);
    dialog.exec();
  };
  const auto chosenRemote = [this]() {
    const QList<QListWidgetItem *> items = ui.remotes->selectedItems();
    return items.isEmpty() ? QString()
                           : items.front()->data(Qt::UserRole + 1).toString();
  };
  {
    auto *configMenu = new QMenu(ui.config);
    configMenu->addAction(QStringLiteral("New remote…"), this,
                          [openSettings]() { openSettings(QString()); });
    QAction *settingsOf = configMenu->addAction(
        QStringLiteral("Settings of the chosen remote…"), this,
        [openSettings, chosenRemote]() {
          if (!chosenRemote().isEmpty()) {
            openSettings(chosenRemote());
          }
        });
    configMenu->addSeparator();
    configMenu->addAction(QStringLiteral("rclone config in a terminal"), this,
                          &MainWindow::rcloneConfig);
    QObject::connect(configMenu, &QMenu::aboutToShow, this,
                     [settingsOf, chosenRemote]() {
                       settingsOf->setEnabled(!chosenRemote().isEmpty());
                     });
    ui.config->setMenu(configMenu);
    ui.config->setPopupMode(QToolButton::MenuButtonPopup);
  }
  ui.remotes->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(
      ui.remotes, &QWidget::customContextMenuRequested, this,
      [this, openSettings](const QPoint &pos) {
        QListWidgetItem *item = ui.remotes->itemAt(pos);
        QMenu menu;
        QAction *settings = nullptr;
        if (item != nullptr) {
          ui.remotes->setCurrentItem(item);
          settings = menu.addAction(QStringLiteral("Settings…"));
        }
        QAction *create = menu.addAction(QStringLiteral("New remote…"));
        QAction *chosen = menu.exec(ui.remotes->viewport()->mapToGlobal(pos));
        if (chosen == create) {
          openSettings(QString());
        } else if (chosen != nullptr && chosen == settings) {
          openSettings(item->data(Qt::UserRole + 1).toString());
        }
      });

  QObject::connect(ui.refresh, &QPushButton::clicked, this,
                   &MainWindow::rcloneListRemotes);

  // What the registry has to say, in one place. The window used to find all
  // of this out for itself by reading rclone's stderr inside the same lambda
  // that drew the icons. See docs/LAYER-SPLIT.md block 2.
  QObject::connect(&RemoteRegistry::instance(), &RemoteRegistry::refreshed,
                   this, &MainWindow::drawRemotes);

  QObject::connect(&RemoteRegistry::instance(), &RemoteRegistry::failed, this,
                   [this](const QString &reason) {
                     QMessageBox::information(
                         this, "Error",
                         "Cannot list remotes\n\n" + reason +
                             "\n\nPlease verify rclone excecutable location.");
                     emit ui.preferences->trigger();
                   });

  QObject::connect(
      &RemoteRegistry::instance(), &RemoteRegistry::passwordRequired, this,
      [this]() {
        bool ok = false;
        const QString password = QInputDialog::getText(
            this, qApp->applicationDisplayName(),
            "Enter password for .rclone.conf configuration file:",
            QLineEdit::Password, QString(), &ok);
        if (ok) {
          SetRclonePassword(password);
          RemoteRegistry::instance().refresh();
        }
      });

  QObject::connect(&RemoteRegistry::instance(), &RemoteRegistry::tooOld, this,
                   [this]() {
                     QMessageBox::critical(
                         this, qApp->applicationDisplayName(),
                         "It seems rclone version you are using is too "
                         "old.\nPlease upgrade to the latest version");
                   });

  QObject::connect(ui.open, &QPushButton::clicked, this, [=]() {
    if (ui.remotes->selectedItems().size() != 0) {
      auto item = ui.remotes->selectedItems().front();
      QString type = item->data(Qt::UserRole).toString();
      // The name on its own, not the label: the label now carries a second
      // line saying when the remote was last uploaded to.
      QString name = item->data(Qt::UserRole + 1).toString();
      QString remoteType = type;

      auto remote = new RemoteWidget(&mIcons, name, remoteType, ui.tabs);

      QObject::connect(remote, &RemoteWidget::addNewMount, this,
                       &MainWindow::addNewMount);
      QObject::connect(remote, &RemoteWidget::addStream, this,
                       &MainWindow::addStream);
      QObject::connect(remote, &RemoteWidget::addTransfer, this,
                       &MainWindow::addTransfer);
      QObject::connect(remote, &RemoteWidget::addSavedTransfer, this,
                       &MainWindow::addSavedTransfer);

      QString nameTrimmed = name;

      if (name.length() > 15) {
        nameTrimmed = nameTrimmed.left(12) + "...";
      }

      int index = ui.tabs->addTab(remote, nameTrimmed);
      ui.tabs->setTabToolTip(index,
                             "type: " + remoteType + "\n\nname: " + name);
      ui.tabs->setCurrentIndex(index);
    }
  });

  QObject::connect(ui.tabs, &QTabWidget::tabCloseRequested, this,
                   [=](const int &index) {
                     // delete remote widget when tab closed
                     ui.tabs->widget(index)->deleteLater();
                   });

  QObject::connect(ui.tabs, &QTabWidget::tabCloseRequested, ui.tabs,
                   &QTabWidget::removeTab);

  QObject::connect(ui.tasksListWidget, &QListWidget::itemClicked, this,
                   [=]() { setTasksButtons(); });

  QObject::connect(ui.tasksListWidget, &QListWidget::currentItemChanged, this,
                   [=]() { setTasksButtons(); });

  QObject::connect(ui.tasksListWidget, &QListWidget::itemChanged, this,
                   [=]() { setTasksButtons(); });

  QObject::connect(ui.tasksListWidget, &QListWidget::itemSelectionChanged, this,
                   [=]() { setTasksButtons(); });

  QObject::connect(ui.tasksListWidget, &QListWidget::itemDoubleClicked, this,
                   [=]() { editSelectedTask(); });

  bool sortTask = settings->value("Settings/sortTask").toBool();

  if (sortTask) {
    ui.actionSortTask->setIcon(sortZAIcon);
    ui.buttonSortTask->setToolTip("Sort Descending");
    ui.tasksListWidget->setSortingEnabled(true);
    ui.tasksListWidget->sortItems(Qt::AscendingOrder);
  } else {
    ui.actionSortTask->setIcon(sortAZIcon);
    ui.buttonSortTask->setToolTip("Sort Ascending");
    ui.tasksListWidget->setSortingEnabled(true);
    ui.tasksListWidget->sortItems(Qt::DescendingOrder);
  }

  QObject::connect(
      ui.tasksListWidget, &QWidget::customContextMenuRequested, this,
      [=](const QPoint &pos) {
        setTasksButtons();
        auto items = ui.tasksListWidget->selectedItems();
        bool isMount = false;
        bool isRunning = false;
        bool isScheduled = false;

        if (items.count() > 0) {

          foreach (auto i, items) {
            JobOptionsListWidgetItem *item =
                static_cast<JobOptionsListWidgetItem *>(i);
            JobOptions *jo = item->GetData();

            if (jo->operation == JobOptions::Mount) {
              isMount = true;
            }

            int widgetsCount = ui.jobs->count();
            for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
              QWidget *widget = ui.jobs->itemAt(j)->widget();

              if (auto transfer = qobject_cast<JobWidget *>(widget)) {
                if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
                    (transfer->isRunning)) {
                  isRunning = true;
                }
              }

              if (auto mount = qobject_cast<MountWidget *>(widget)) {
                if ((mount->getUniqueID() == jo->uniqueId.toString()) &&
                    (mount->isRunning)) {
                  isRunning = true;
                }
              }

              if (!isScheduled) {
                isScheduled = taskIsScheduled(jo->uniqueId.toString());
              }
            }
          }

          QMenu menu;
          if (!isMount) {
            menu.addAction(ui.actionAddToQueue);
            menu.addAction(ui.actionAddToScheduler);
          }
          menu.addSeparator();
          if (!isMount) {
            if (!isRunning) {
              menu.addAction(ui.actionDryRun);
            }
          }
          if (!isRunning) {
            menu.addAction(ui.actionRun);
          }
          // A bisync's first run starts the pair afresh. Asked for here, by
          // hand, and for this one run: the task stays an ordinary bisync.
          if (!isRunning && items.count() == 1) {
            JobOptions *jo =
                static_cast<JobOptionsListWidgetItem *>(items.first())->GetData();
            if (jo->operation == JobOptions::Bisync) {
              QAction *first = menu.addAction("Run first time (resync)");
              first->setStatusTip("rclone bisync --resync: needed before the "
                                  "first run, and when rclone says so");
              QObject::connect(first, &QAction::triggered, this, [this, jo]() {
                jo->resync = true;
                runItem(jo, "task", QUuid::createUuid().toString(), false);
                jo->resync = false;
              });
            }
          }
          // The page's Watch folder: an upload that runs itself whenever its
          // folder changes, once the folder is quiet.
          if (items.count() == 1) {
            JobOptions *jo =
                static_cast<JobOptionsListWidgetItem *>(items.first())->GetData();
            if (FolderWatches::WhyNot(jo->uniqueId.toString()).isEmpty()) {
              const QString id = jo->uniqueId.toString();
              QAction *watch = menu.addAction("Watch folder for changes");
              watch->setCheckable(true);
              watch->setChecked(FolderWatches::instance().find(id) != nullptr);
              watch->setStatusTip("Queue this task whenever its folder "
                                  "changes, once the folder is quiet");
              QObject::connect(watch, &QAction::toggled, this, [this, id](bool on) {
                if (!on) {
                  FolderWatches::instance().unwatch(id);
                  return;
                }
                bool ok = false;
                const int quiet = QInputDialog::getInt(
                    this, "Watch folder",
                    "Queue it once its folder has been quiet for how many "
                    "seconds?\n\nEverything in the folder now counts as "
                    "already sent.",
                    30, 1, 86400, 1, &ok);
                QString why;
                if (ok && !FolderWatches::instance().watch(id, quiet, &why)) {
                  QMessageBox::warning(this, "Watch folder", why);
                }
              });
            }
          }
          if (isRunning) {
            menu.addAction(ui.actionStop);
          }
          menu.addSeparator();
          if (items.count() == 1) {
            menu.addAction(ui.actionEdit);
          }
          if (!isRunning && !isScheduled) {
            menu.addAction(ui.actionDelete);
          }
          menu.exec(ui.tasksListWidget->viewport()->mapToGlobal(pos));
        }
      });

  QObject::connect(ui.queueListWidget, &QWidget::customContextMenuRequested,
                   this, [=](const QPoint &pos) {
                     QMenu menu;
                     menu.addAction(ui.actionUpQueue);
                     menu.addAction(ui.actionDownQueue);
                     menu.addSeparator();
                     menu.addAction(ui.actionRemoveFromQueue);
                     menu.exec(
                         ui.queueListWidget->viewport()->mapToGlobal(pos));
                   });

  QObject::connect(ui.actionCleanNotRunning, &QAction::triggered, this, [=]() {
    int jobsCount = ((ui.jobs->count() - 2) / 2 - mJobCount);

    int button = QMessageBox::question(this, "Rclone Browser",
                                       QString("There are %1 inactive job(s).\n"
                                               "\nDo you want to clean them?")
                                           .arg(jobsCount),
                                       QMessageBox::Yes | QMessageBox::No,
                                       QMessageBox::No);

    if (button == QMessageBox::Yes) {
      int widgetsCount = ui.jobs->count();
      for (int i = widgetsCount - 2; i >= 0; i = i - 2) {
        QWidget *widget = ui.jobs->itemAt(i)->widget();
        if (auto mount = qobject_cast<MountWidget *>(widget)) {
          if (!(mount->isRunning)) {
            emit mount->closed();
          }
        } else if (auto transfer = qobject_cast<JobWidget *>(widget)) {
          if (!(transfer->isRunning)) {
            emit transfer->closed();
          }
        } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
          if (!(stream->isRunning)) {
            emit stream->closed();
          }
        }
      }
    }
  });

  //!!!  QObject::connect(ui.actionStopAllTransfers
  QObject::connect(ui.actionStopAllTransfers, &QAction::triggered, this, [=]() {
    mDoNotSort = true;

    // we only stop transfer jobs - others are intact
    if (mTransferJobCount != 0) {

      int button = QMessageBox::question(
          this, "Rclone Browser",
          QString("There are %1 transfer job(s) running.\n"
                  "\nDo you want to stop  them?")
              .arg(mTransferJobCount),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

      if (button == QMessageBox::Yes) {

        // if queue is running and active stop it
        // to prevent race condition with new queue task auto starting
        // (triggered by stopping tasks)
        bool queueActive = false;

        if ((mQueueStatus == true) && mQueueTaskRunning &&
            (ui.queueListWidget->count() > 0)) {
          queueActive = true;
          // Pause before the jobs are killed so the queue does not start the
          // next one in the middle of stopping everything. The entry whose
          // job is killed stays: a paused queue keeps what it holds, which is
          // how Stop puts a task back in line rather than out of it.
          JobQueue::instance().pause();

          setQueueButtons();
        }

        // now safely terminate all running transfers
        int widgetsCount = ui.jobs->count();
        for (int i = widgetsCount - 2; i >= 0; i = i - 2) {
          QWidget *widget = ui.jobs->itemAt(i)->widget();
          if (auto transfer = qobject_cast<JobWidget *>(widget)) {
            if (transfer->isRunning && transfer->isTransfer()) {
              emit transfer->cancel();
            }
          }
        }

        // restart queue if it was active before
        if (queueActive == true) {
          mQueueStatus = true;

          if (ui.queueListWidget->count() == 0) {
            // Switched on with nothing in it counts as the queue having
            // emptied. ScriptRunner decides whether anything is configured.
            ScriptRunner::instance().run(
                ScriptRunner::Reason::QueueEmpty);
          }

          if (ui.queueListWidget->count() > 0) {
            // start task
            // no transfer job is running as we just stopped all - we can start
            // without checking other running jobs
            JobOptionsListWidgetItem *item =
                static_cast<JobOptionsListWidgetItem *>(
                    ui.queueListWidget->item(0));
            mQueueTaskRunning = true;
            runItem(item->GetData(), "queue", item->GetRequestId());
            ui.queueListWidget->item(0)->setBackground(Qt::darkGreen);
            setQueueButtons();
          } else {
            mQueueTaskRunning = false;
          }
        }
      }
    }

    mDoNotSort = false;
    sortJobs();
  });

  QObject::connect(ui.actionSortTask, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    if (sortTask) {
      ui.actionSortTask->setIcon(sortAZIcon);
      ui.buttonSortTask->setToolTip("Sort Ascending");
      ui.tasksListWidget->setSortingEnabled(true);
      ui.tasksListWidget->sortItems(Qt::DescendingOrder);
      settings->setValue("Settings/sortTask", "false");
    } else {
      ui.actionSortTask->setIcon(sortZAIcon);
      settings->setValue("Settings/sortTask", "true");
      ui.tasksListWidget->setSortingEnabled(true);
      ui.tasksListWidget->sortItems(Qt::AscendingOrder);
      ui.buttonSortTask->setToolTip("Sort Descending");
    }
  });

  QObject::connect(ui.actionEdit, &QAction::triggered, this, [=]() {
    auto items = ui.tasksListWidget->selectedItems();

    if (items.count() != 1) {
      QMessageBox::information(this, tr("Edit task"),
                               tr("Please select one task to edit"));
    }

    else {
      editSelectedTask();
    }
  });

  QObject::connect(ui.actionDryRun, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, sortTask);

    QString itemsToRun;

    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToRun = itemsToRun + jo->description + "\n";
    }

    if (items.count() > 0) {
      int button = QMessageBox::question(
          this, "Dry run",
          QString(
              "Are you sure you want to dry run the following task(s)?\n\n" +
              itemsToRun),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
      if (button == QMessageBox::Yes) {
        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);
          runItem(item->GetData(), "task", QUuid::createUuid().toString(),
                  true);
        }
      }
    }
    ui.tasksListWidget->setFocus();
  });

  QObject::connect(ui.actionStop, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, sortTask);

    QString itemsToStop;

    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToStop = itemsToStop + jo->description + "\n";
    }

    if (items.count() > 0) {
      int button = QMessageBox::question(
          this, "Stop tasks",
          QString("Are you sure you want to stop the following task(s)?\n\n" +
                  itemsToStop),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
      if (button == QMessageBox::Yes) {
        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);

          JobOptions *jo = item->GetData();

          int widgetsCount = ui.jobs->count();
          for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
            QWidget *widget = ui.jobs->itemAt(j)->widget();

            if (auto transfer = qobject_cast<JobWidget *>(widget)) {
              if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
                  (transfer->isRunning)) {
                transfer->cancel();
              }
            }
            if (auto mount = qobject_cast<MountWidget *>(widget)) {
              if ((mount->getUniqueID() == jo->uniqueId.toString()) &&
                  (mount->isRunning)) {
                mount->cancel();
              }
            }
          }
        }
      }
    }
    ui.tasksListWidget->setFocus();
  });

  QObject::connect(ui.actionRun, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, sortTask);

    QString itemsToRun;
    QString itemsAlreadyRunning;

    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToRun = itemsToRun + jo->description + "\n";

      // check if task already running
      int widgetsCount = ui.jobs->count();
      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *widget = ui.jobs->itemAt(j)->widget();

        if (auto transfer = qobject_cast<JobWidget *>(widget)) {
          if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
              (transfer->isRunning)) {
            itemsAlreadyRunning = itemsAlreadyRunning + jo->description + "\n";
          }
        }

        if (auto mount = qobject_cast<MountWidget *>(widget)) {
          if ((mount->getUniqueID() == jo->uniqueId.toString()) &&
              (mount->isRunning)) {
            itemsAlreadyRunning = itemsAlreadyRunning + jo->description + "\n";
          }
        }
      }
    }

    if (!itemsAlreadyRunning.isEmpty()) {
      QMessageBox::critical(
          this, "Run",
          QString("Failed as the following task(s) are already running.\n\n" +
                  itemsAlreadyRunning),
          QMessageBox::Ok);
      return;
    }

    if (items.count() > 0) {
      int button = QMessageBox::question(
          this, "Run",
          QString("Are you sure you want to run the following task(s)?\n\n" +
                  itemsToRun),
          QMessageBox::No | QMessageBox::Yes, QMessageBox::No);
      if (button == QMessageBox::Yes) {

        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);
          // An id of its own. This passed the same literal word for every
          // run, and the history keeps one row per id -- so each run
          // started here overwrote the one before it, and kept the
          // date of the very first. A run stopped by hand a minute ago
          // was filed under a day in August and looked as if it had
          // never been recorded.
          runItem(item->GetData(), "task", QUuid::createUuid().toString());
        }
      }
    }
    ui.tasksListWidget->setFocus();
    setTasksButtons();
  });

  QObject::connect(ui.actionDelete, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, sortTask);

    QString itemsToDelete;
    QString itemsAlreadyRunning;

    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToDelete = itemsToDelete + jo->description + "\n";

      // check if any tasks already running
      int widgetsCount = ui.jobs->count();
      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *widget = ui.jobs->itemAt(j)->widget();

        if (auto transfer = qobject_cast<JobWidget *>(widget)) {
          if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
              (transfer->isRunning)) {
            itemsAlreadyRunning = itemsAlreadyRunning + jo->description + "\n";
          }
        }
        if (auto mount = qobject_cast<MountWidget *>(widget)) {
          if ((mount->getUniqueID() == jo->uniqueId.toString()) &&
              (mount->isRunning)) {
            itemsAlreadyRunning = itemsAlreadyRunning + jo->description + "\n";
          }
        }
      }
    }

    // don't delete running tasks
    if (!itemsAlreadyRunning.isEmpty()) {
      QMessageBox::critical(
          this, "Run",
          QString("Failed as the following task(s) are running:\n\n" +
                  itemsAlreadyRunning +
                  "\n\nYou can't delete running tasks.\nStop them first."),
          QMessageBox::Ok);
      ui.tasksListWidget->setFocus();
      setTasksButtons();
      return;
    }

    if (items.count() > 0) {
      // all clear - delete
      int button = QMessageBox::warning(
          this, "Delete",
          QString("Are you sure you want to delete the following task(s)?\n\n" +
                  itemsToDelete),
          QMessageBox::No | QMessageBox::Yes, QMessageBox::No);

      if (button == QMessageBox::Yes) {

        QStringList itemsIDsToDelete;
        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);
          JobOptions *jo = item->GetData();
          itemsIDsToDelete << jo->uniqueId.toString();
        }
        for (const auto &i : itemsIDsToDelete) {
          int widgetsCount = ui.tasksListWidget->count();
          for (int j = widgetsCount - 1; j >= 0; j = j - 1) {
            JobOptionsListWidgetItem *item =
                static_cast<JobOptionsListWidgetItem *>(
                    ui.tasksListWidget->item(j));
            JobOptions *jo = item->GetData();
            if (jo->uniqueId.toString() == i) {
              {
                ListOfJobOptions::getInstance()->Forget(jo);
              }
            }
          }
        }

      } else {
        ui.tasksListWidget->setFocus();
      }
    }

    // restore active tasks colours
    int widgetsCount = ui.jobs->count();
    for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(k));

      JobOptions *joTasks = item->GetData();

      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *widget = ui.jobs->itemAt(j)->widget();

        if (auto transfer = qobject_cast<JobWidget *>(widget)) {
          if ((transfer->getUniqueID() == joTasks->uniqueId.toString()) &&
              (transfer->isRunning)) {
            ui.tasksListWidget->item(k)->setBackground(Qt::darkGreen);
          }
        }

        if (auto mount = qobject_cast<MountWidget *>(widget)) {
          if ((mount->getUniqueID() == joTasks->uniqueId.toString()) &&
              (mount->isRunning)) {
            ui.tasksListWidget->item(k)->setBackground(Qt::darkGreen);
          }
        }
      }
    }
  });

  //!!! QObject::connect(ui.actionStartScheduler
  QObject::connect(ui.actionStartScheduler, &QAction::triggered, this, [=]() {
    mDoNotSort = true;
    SchedulerStore::instance().start();

    for (SchedulerWidget *scheduler : schedulerWidgets()) {
      scheduler->startScheduler();
    }

    refreshSchedulerView();
    mDoNotSort = false;
    sortJobs();
  });

  //!!!  QObject::connect(ui.actionStopScheduler
  QObject::connect(ui.actionStopScheduler, &QAction::triggered, this, [=]() {
    mDoNotSort = true;
    SchedulerStore::instance().pause();

    for (SchedulerWidget *scheduler : schedulerWidgets()) {
      scheduler->stopScheduler();
    }

    refreshSchedulerView();
    mDoNotSort = false;
    sortJobs();
  });

  //!!!  QObject::connect(ui.actionSortByStatus
  QObject::connect(ui.actionSortByStatus, &QAction::triggered, this, [=]() {
    ui.buttonSortByTime->setStyleSheet("QToolButton {border: 0;}");
    ui.buttonSortByStatus->setStyleSheet("QToolButton {}");

    if (mJobsSort != "byDate") {
      mJobsStatusSortOrder = !mJobsStatusSortOrder;
    }

    mJobsSort = "byStatus";

    if (mJobsStatusSortOrder) {
      ui.buttonSortByStatus->setIcon(sortAZIcon);
    } else {
      ui.buttonSortByStatus->setIcon(sortZAIcon);
    }

    sortJobs();
  });

  //!!!  QObject::connect(ui.actionSortByTime
  QObject::connect(ui.actionSortByTime, &QAction::triggered, this, [=]() {
    ui.buttonSortByStatus->setStyleSheet("QToolButton {border: 0;}");
    ui.buttonSortByTime->setStyleSheet("QToolButton {}");

    // flip sort order
    if (mJobsSort != "byStatus") {
      mJobsTimeSortOrder = !mJobsTimeSortOrder;
    }

    mJobsSort = "byDate";

    if (mJobsTimeSortOrder) {
      ui.buttonSortByTime->setIcon(sortTimeAZIcon);
    } else {
      ui.buttonSortByTime->setIcon(sortTimeZAIcon);
    }

    sortJobs();
  });

  //!!!  QObject::connect(ui.actionAddToScheduler
  QObject::connect(ui.actionAddToScheduler, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, !sortTask);

    QString itemsToAdd;

    // create list of selected tasks' names
    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToAdd = itemsToAdd + jo->description + "\n";

      if (jo->operation == JobOptions::Mount) {

        QMessageBox::information(
            this, tr("Mount tasks selected!"),
            tr("You selected mount tasks - they can't be added to the queue."));

        return;
      }
    }

    if (items.count() > 0) {
      int button = QMessageBox::question(
          this, "Add to the scheduler",
          QString("Are you sure you want to add the following "
                  "task(s) to the scheduler?\n\n" +
                  itemsToAdd),
          QMessageBox::No | QMessageBox::Yes, QMessageBox::No);

      if (button == QMessageBox::Yes) {

        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);

          JobOptions *jo = item->GetData();

          jo->uniqueId.toString();
          QStringList args;
          args << "NewScheduler";
          addScheduler(jo->uniqueId.toString(), jo->description, args);

          // A schedule added while the scheduler is switched off has to
          // start out switched off as well, or it would go off before anyone
          // turned the scheduler on. The two branches used to differ in how
          // they wrote the tab too, which was never the point of the test.
          if (!SchedulerStore::instance().isRunning()) {
            for (SchedulerWidget *scheduler : schedulerWidgets()) {
              scheduler->stopScheduler();
            }
          }
          refreshSchedulerView();
        }
        listTasks();
        //        saveSchedulerFile();
      } else {
        return;
      }
    }
  });

  //!!! QObject::connect(ui.actionAddToQueue
  QObject::connect(ui.actionAddToQueue, &QAction::triggered, this, [=]() {
    auto selection = ui.tasksListWidget->selectedItems();

    auto settings = GetSettings();
    bool sortTask = settings->value("Settings/sortTask").toBool();

    auto items = sortListWidget(selection, sortTask);

    QString itemsToAdd;

    // create list of selected tasks' names
    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();
      itemsToAdd = itemsToAdd + jo->description + "\n";

      if (jo->operation == JobOptions::Mount) {

        QMessageBox::information(
            this, tr("Mount tasks selected!"),
            tr("You selected mount tasks - they can't be added to the queue."));

        return;
      }
    }

    // if queue is empty we have to try to start first task
    if (items.count() > 0) {
      int button = QMessageBox::question(
          this, "Add to the queue",
          QString("Are you sure you want to add the following "
                  "task(s) to the queue?\n\n" +
                  itemsToAdd),
          QMessageBox::No | QMessageBox::Yes, QMessageBox::No);

      if (button == QMessageBox::Yes) {

        foreach (auto i, items) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(i);

          JobOptions *jo = item->GetData();

          QIcon jobIcon;

          if (jo->jobType == JobOptions::JobType::Download) {
            if (jo->operation == JobOptions::Mount) {
              jobIcon = mMountIcon;
            } else {
              jobIcon = mDownloadIcon;
            }
          }
          if (jo->jobType == JobOptions::JobType::Upload) {
            jobIcon = mUploadIcon;
          }

          // The queue gives the run its id and announces the change; the row
          // for it is drawn by refreshQueueView(), not added here as well.
          Q_UNUSED(jobIcon);
          JobQueue::instance().enqueue(jo->uniqueId.toString(), false, QString(), "window");
        }

        if (ui.queueListWidget->count() > 0) {
          ui.buttonPurgeQueue->setEnabled(true);
        } else {
          ui.buttonPurgeQueue->setEnabled(false);
        }
        ui.queueListWidget->setFocus();
      } else {
        // user pressed No
        return;
      }
    }

    // enqueue() has already started the head entry if this was the moment,
    // and refreshQueueView() has drawn the tab. What stood here did both by
    // hand, in four branches.
  });

  //!!!  QObject::connect(ui.actionStartQueue
  QObject::connect(ui.actionStartQueue, &QAction::triggered, this, [=]() {
    // start() switches the queue on, remembers it, and gives the head entry
    // its turn. refreshQueueView() draws the buttons, the labels and the tab
    // from the queue afterwards -- all of which was written out here.
    JobQueue::instance().start();

  });

  QObject::connect(ui.actionStopQueue, &QAction::triggered, this, [=]() {
    // Pausing, and remembering that it is paused, is the queue's own job.
    JobQueue::instance().pause();


    if (!(ui.queueListWidget->item(0) == nullptr)) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(ui.queueListWidget->item(0));

      JobOptions *jo = item->GetData();

      int widgetsCount = ui.jobs->count();
      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *widget = ui.jobs->itemAt(j)->widget();
        if (auto transfer = qobject_cast<JobWidget *>(widget)) {

          if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
              (transfer->isRunning)) {

            if (transfer->getRequestId() == item->GetRequestId()) {

              emit transfer->cancel();
            }
          }
        }
      }
    }

  });

  //!!! QObject::connect(ui.actionPurgeQueue
  QObject::connect(ui.actionPurgeQueue, &QAction::triggered, this, [=]() {
    if (ui.queueListWidget->count() > 0) {

      int button = QMessageBox::warning(
          this, "Clean the queue",
          QString("Are you sure you want to remove all\nnot running tasks from "
                  "the queue?"),
          QMessageBox::No | QMessageBox::Yes, QMessageBox::No);

      if (button == QMessageBox::Yes) {

        // Everything except the one that is running, which is what the
        // button has always promised. The queue decides what "except the one
        // running" means; the rows follow it.
        const int first = JobQueue::instance().taskIsRunning() ? 1 : 0;

        while (ui.queueListWidget->count() > first) {
          JobOptionsListWidgetItem *item_queue =
              static_cast<JobOptionsListWidgetItem *>(
                  ui.queueListWidget->item(first));
          ui.queueListWidget->takeItem(first);
        }

        JobQueue::instance().clear();

        {
          ui.buttonRemoveFromQueue->setEnabled(false);
          ui.buttonPurgeQueue->setEnabled(false);
          ui.buttonUpQueue->setEnabled(false);
          ui.buttonDownQueue->setEnabled(false);
        }
      } else {
        ui.queueListWidget->setFocus();
      }
    }

  });

  QObject::connect(ui.actionRemoveFromQueue, &QAction::triggered, this, [=]() {
    if (mQueueStatus) {

      if (mQueueCount > 0) {

        JobOptionsListWidgetItem *item_queue =
            static_cast<JobOptionsListWidgetItem *>(
                ui.queueListWidget->item(ui.queueListWidget->currentRow()));

        QString requestId = item_queue->GetRequestId();

        // The schedule whose run this was hears it from the queue -- see
        // JobQueue::removed, connected in watchAppCore().
        // The queue is told which run is leaving, not which row: rows are
        // what shows it. It refuses to drop the one that is running,
        // which is the same thing the greyed-out button has said.
        // Only the queue is told. The row goes when the view redraws --
        // taking it out here as well took the next one with it.
        JobQueue::instance().remove(requestId);

        if (ui.queueListWidget->currentRow() == 0 ||
            ui.queueListWidget->currentRow() ==
                ui.queueListWidget->count() - 1) {
          ui.buttonDownQueue->setEnabled(false);
        } else {
          ui.buttonDownQueue->setEnabled(true);
        }

        if (ui.queueListWidget->currentRow() == 0 ||
            ui.queueListWidget->currentRow() == 1) {
          ui.buttonUpQueue->setEnabled(false);
        } else {
          ui.buttonUpQueue->setEnabled(true);
        }
      }
      if (ui.queueListWidget->count() == 1) {
        ui.buttonRemoveFromQueue->setEnabled(false);
      }

    } else {

      JobOptionsListWidgetItem *item_queue =
          static_cast<JobOptionsListWidgetItem *>(
              ui.queueListWidget->item(ui.queueListWidget->currentRow()));

      QString requestId = item_queue->GetRequestId();

      // Only the queue is told. The row goes when the view redraws --
      // taking it out here as well took the next one with it.
      JobQueue::instance().remove(requestId);

      if (ui.queueListWidget->currentRow() == ui.queueListWidget->count() - 1) {
        ui.buttonDownQueue->setEnabled(false);
      } else {
        ui.buttonDownQueue->setEnabled(true);
      }
      if (ui.queueListWidget->currentRow() == 0) {
        ui.buttonUpQueue->setEnabled(false);
      } else {
        ui.buttonUpQueue->setEnabled(true);
      }

    }

    // The buttons and the tab are read from the queue, in one place, by
    // refreshQueueView(). Setting them here as well is a second path from the
    // same state to the same screen, and the two do not have to agree.
  });

  QObject::connect(ui.actionDownQueue, &QAction::triggered, this, [=]() {
    // Reordering belongs to the queue. Taking the row out and putting it back
    // moved what was on screen while the queue kept the old order, and the
    // next redraw undid it -- the same double-handling that made Remove take
    // two entries at once.
    const int row = ui.queueListWidget->currentRow();
    if (JobQueue::instance().move(row, row + 1)) {
      ui.queueListWidget->setCurrentRow(row + 1);
    }
  });


  QObject::connect(ui.actionUpQueue, &QAction::triggered, this, [=]() {
    const int row = ui.queueListWidget->currentRow();
    if (JobQueue::instance().move(row, row - 1)) {
      ui.queueListWidget->setCurrentRow(row - 1);
    }
  });


  QObject::connect(ui.queueListWidget, &QListWidget::itemChanged, this,
                   [=]() { setQueueButtons(); });

  QObject::connect(ui.queueListWidget, &QListWidget::itemClicked, this,
                   [=]() { setQueueButtons(); });

  QObject::connect(ui.queueListWidget, &QListWidget::currentItemChanged, this,
                   [=]() { setQueueButtons(); });

  QObject::connect(ui.queueListWidget, &QListWidget::itemSelectionChanged, this,
                   [=]() { setQueueButtons(); });

  QObject::connect(ListOfJobOptions::getInstance(),
                   &ListOfJobOptions::tasksListUpdated, this,
                   &MainWindow::listTasks);

  mUploadIcon = arrowUpIcon;
  mDownloadIcon = arrowDownIcon;
  mMountIcon = mount1Icon;

  // The history belongs inside Jobs rather than beside it: it is the same
  // subject seen at a different time. Split here in code rather than in the
  // .ui file because everything from index 3 onwards is addressed by number
  // in this file (Queue is 3, Scheduler is 4) and this must not move them.
  //
  // What was the whole Jobs page becomes the "Running" half -- toolbar
  // included, since Stop All, Clean and the two Sort buttons only ever meant
  // the jobs running now.
  {
    // The whole Jobs page becomes the "Running" half untouched -- taken out
    // of the outer tabs and put back inside a page of its own. Moving the
    // page rather than its contents is what makes this safe: taking a laid
    // out page apart and rebuilding it left the toolbar parented to the old
    // page and drawn underneath, which looked exactly like it had vanished.
    QWidget *runningPage = ui.tabs->widget(1);
    ui.tabs->removeTab(1); // does not delete the page

    auto *jobsPage = new QWidget(ui.tabs);
    auto *jobsLayout = new QVBoxLayout(jobsPage);
    jobsLayout->setContentsMargins(0, 0, 0, 0);

    auto *jobTabs = new QTabWidget(jobsPage);
    jobTabs->addTab(runningPage, "Running");

    mHistory = new HistoryWidget(jobTabs);
    const int historyIndex = jobTabs->addTab(mHistory, "History");
    jobsLayout->addWidget(jobTabs);

    ui.tabs->insertTab(1, jobsPage, "Jobs");

    QObject::connect(jobTabs, &QTabWidget::currentChanged, this,
                     [this, historyIndex](int index) {
                       // Cheap, and it means the tab never shows a run that
                       // ended while the other half was in front.
                       if (index == historyIndex) {
                         mHistory->refresh();
                       }
                     });
  }

  // Every transfer gets a card, whoever started it.
  //
  // Only a transfer. A mount has its own tab, and check, dedupe and export
  // show their output in the window that started them -- they go through the
  // registry for the history row, the log file and one way of starting
  // rclone, not to be drawn twice. See docs/LAYER-SPLIT.md block 5.
  QObject::connect(&JobRegistry::instance(), &JobRegistry::jobStarted, this,
                   [this](RunningJob *job) {
                     if (job->kind() == JobKind::Transfer) {
                       addJobCard(job);
                     }
                     // A serve, or a stream for the page: on the next turn,
                     // because whoever started it says where it listens
                     // just after starting it.
                     if (job->kind() == JobKind::Serve ||
                         job->kind() == JobKind::Stream) {
                       QPointer<RunningJob> guarded(job);
                       QTimer::singleShot(0, this, [this, guarded]() {
                         if (guarded) {
                           addServingCard(guarded);
                         }
                       });
                     }
                     // A mount this window is not in the middle of starting
                     // itself. On the next turn of the event loop, because
                     // whoever started it sets its script just after
                     // starting it, and the card shows whether there is one.
                     if (job->kind() == JobKind::Mount && !mStartingMount) {
                       QPointer<RunningJob> guarded(job);
                       QTimer::singleShot(0, this, [this, guarded]() {
                         if (guarded) {
                           addMountCard(guarded, guarded->description().source,
                                        guarded->description().dest,
                                        guarded->mountScript());
                         }
                       });
                     }
                   });

  // A transfer starting or ending is when "last uploaded" changes.
  QObject::connect(&JobRegistry::instance(), &JobRegistry::jobStarted, this,
                   [this](RunningJob *) { refreshRemoteActivity(); });
  QObject::connect(&JobRegistry::instance(), &JobRegistry::jobFinished, this,
                   [this](RunningJob *) { refreshRemoteActivity(); });

  // And a card for anything already going. AppCore reads the stored queue
  // before this window exists, so a queue left running has its first job
  // under way by now -- and a job that started before anyone was listening
  // would otherwise be running with nothing on screen to show it.
  for (RunningJob *job : JobRegistry::instance().jobs()) {
    if (job->isRunning() && job->kind() == JobKind::Transfer) {
      addJobCard(job);
    }
    if (job->isRunning() &&
        (job->kind() == JobKind::Serve || job->kind() == JobKind::Stream)) {
      addServingCard(job);
    }
  }

  // From here the queue drives itself and the tab is drawn from it.
  QObject::connect(&JobQueue::instance(), &JobQueue::changed, this,
                   [this]() { refreshQueueView(); });
  // The queue emptying is ScriptRunner's to hear, not this window's. It
  // listens to the same signal, so a queue that empties with no window open
  // still runs what the user asked for. See docs/LAYER-SPLIT.md block 1.

  // remove close button from these tabs
  ui.tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(1, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(1, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(2, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(2, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(3, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(3, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(4, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(4, QTabBar::LeftSide, nullptr);

  ui.tabs->setCurrentIndex(0);

  {
    restoreSchedulersFromFile();
    listTasks();
    addTasksToQueue();
  }

  if (!SchedulerStore::instance().isRunning()) {

    // Shown as stopped, nothing called off: see stopScheduler().
    for (SchedulerWidget *scheduler : schedulerWidgets()) {
      scheduler->stopScheduler(false);
    }

    refreshSchedulerView();
  }

  // The clock, the stored queue and the schedules are AppCore's, started by
  // main() before this window exists. All that is left here is watching.
  watchAppCore();

  // Whether the queue was left running is the queue's own memory, not a key
  // this window reads for itself.
  if (JobQueue::instance().isRunning()) {
    ui.actionStartQueue->trigger();
  }

  QObject::connect(mSystemTray, &QSystemTrayIcon::activated, this,
                   [=](QSystemTrayIcon::ActivationReason reason) {
                     if (reason == QSystemTrayIcon::DoubleClick ||
                         reason == QSystemTrayIcon::Trigger) {
                       showNormal();
                       mSystemTray->setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
                       osxShowDockIcon();
#endif
                     }
                   });

  QObject::connect(mSystemTray, &QSystemTrayIcon::messageClicked, this, [=]() {
    showNormal();
    mSystemTray->setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
    osxShowDockIcon();
#endif

    ui.tabs->setCurrentIndex(1);
    if (mLastFinished) {
      mLastFinished->showDetails();
      ui.jobsArea->ensureWidgetVisible(mLastFinished);
    }
  });

  QMenu *trayMenu = new QMenu(this);
  QObject::connect(
      trayMenu->addAction("&Show"), &QAction::triggered, this, [=]() {
        MainWindow::setWindowState((windowState() & ~Qt::WindowMinimized) |
                                   Qt::WindowActive);
        MainWindow::show();  // bring window to top on macOS
        MainWindow::raise(); // bring window from minimized state on macOS
        MainWindow::activateWindow(); // bring window to front/unminimize on
                                      // windows
        mSystemTray->setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
        osxShowDockIcon();
#endif
      });

  QObject::connect(trayMenu->addAction("&Quit"), &QAction::triggered, this,
                   [=]() {
                     if (canClose()) {
                       saveQueueFile();
                       saveSchedulerFile();
                       QApplication::quit();
                     }
                   });

  mSystemTray->setContextMenu(trayMenu);

  mStatusMessage = new QLabel();
  ui.statusBar->addWidget(mStatusMessage);
  ui.statusBar->setStyleSheet("QStatusBar::item { border: 0; }");

  QTimer::singleShot(0, ui.remotes, SLOT(setFocus()));

  QString rclone = GetRclone();
  if (rclone.isEmpty()) {
    rclone = QStandardPaths::findExecutable("rclone");
    if (rclone.isEmpty()) {
      QMessageBox::information(
          this, "Error",
          "Cannot check rclone version!\nPlease verify rclone location.");
      emit ui.preferences->trigger();
    } else {
      auto settings = GetSettings();
      settings->setValue("Settings/rclone", rclone);
      SetRclone(rclone);
      rcloneGetVersion();
    }
  } else {
    rcloneGetVersion();
  }

  // we start all auto mount tasks with 1s delay - so RB has chance to start
  // properly
  // The mounts marked to start with the program are AppCore's to start now
  // (AppCore::startAutoMounts), so a daemon starts them too. They come up as
  // cards like any mount this window did not start itself.

  // start minimised to tray
  if ((settings->value("Settings/startMinimisedToTray").toBool())) {
#ifdef Q_OS_MACOS
    osxHideDockIcon();
#endif
    mSystemTray->show();
    QTimer::singleShot(0, this, SLOT(hide()));
  }
}

MainWindow::~MainWindow() {
  ApiServer::setScreenGrab(nullptr);
  auto settings = GetSettings();
  settings->setValue("MainWindow/geometry", saveGeometry());
}

QList<QListWidgetItem *>
MainWindow::sortListWidget(const QList<QListWidgetItem *> &list,
                           bool sortOrder) {

  QList<QListWidgetItem *> sortedList = list;

  int n = sortedList.size();
  int min_idx;

  // basic selection sort algorithm
  for (int i = 0; i < (n - 1); i++) {
    min_idx = i;
    for (int j = i + 1; j < n; j++) {

      JobOptionsListWidgetItem *item_j =
          static_cast<JobOptionsListWidgetItem *>(sortedList.at(j));
      JobOptions *jo_j = item_j->GetData();

      JobOptionsListWidgetItem *item_min_idx =
          static_cast<JobOptionsListWidgetItem *>(sortedList.at(min_idx));
      JobOptions *jo_min_idx = item_min_idx->GetData();

      if (sortOrder) {
        if ((jo_j->description).toUpper() <
            (jo_min_idx->description).toUpper()) {
          min_idx = j;
        }
      } else {
        if ((jo_j->description).toUpper() >
            (jo_min_idx->description).toUpper()) {
          min_idx = j;
        }
      }
    }

#if QT_VERSION >= QT_VERSION_CHECK(5, 13, 0)
    sortedList.swapItemsAt(min_idx, i);
#else
    sortedList.swap(min_idx, i);
#endif
  }
  return sortedList;
}

// What the quit is still waiting for, in words.
//
// The notice used to say only "terminating all processes, please wait", which
// is no help when the wait never ends: there was no way to tell a slow unmount
// from a job the application had lost track of. Naming them turns the next
// stuck quit into a report that says what it was stuck on.
static QString describeRunningJobs(const QList<StreamWidget *> &streams) {
  QStringList lines;

  for (const RunningJob *job : JobRegistry::instance().jobs()) {
    if (!job->isRunning()) {
      continue;
    }
    const QString what = job->kind() == JobKind::Mount
                             ? QStringLiteral("mount")
                             : QStringLiteral("transfer");
    lines << QStringLiteral("  %1: %2").arg(what, job->description().info);
  }

  for (int i = 0; i < streams.size(); ++i) {
    lines << QStringLiteral("  stream");
  }

  return lines.join(QLatin1Char('\n'));
}

void MainWindow::quitApp(void) {
  // wait for all processes to stop
  if (mQuitInfoDelay == 3) {

    QMessageBox *msgBox = new QMessageBox(
        QMessageBox::Warning, "Quitting",
        "Terminating all processes\nbefore quitting, please wait.",
        QMessageBox::NoButton, this);
    msgBox->setWindowFlags(Qt::Dialog | Qt::WindowTitleHint |
                           Qt::CustomizeWindowHint | Qt::FramelessWindowHint);
    msgBox->setStandardButtons(QMessageBox::NoButton);
    msgBox->setCursor(Qt::WaitCursor);
    msgBox->setAttribute(Qt::WA_DeleteOnClose);

    msgBox->show();

    mQuittingErrorMsgBox = msgBox;
  }

  // Whether anything is still running is asked of the registry, which owns
  // the processes, rather than worked out by reading isRunning off each card.
  //
  // Reading the cards is what made quitting hang: a card that had lost track
  // of its process -- or one still in the layout waiting to be deleted --
  // reported "running" for ever, and the wait had no way of ever ending. The
  // registry cannot be out of step with itself, because it is what starts and
  // ends the processes.
  //
  // Streams are still counted the old way: they are not in the registry yet
  // (docs/API.md S10), and leaving them out would quit while one is playing.
  bool processActive = JobRegistry::instance().runningCount() > 0;
  bool unmountingFailed = false;
  QList<StreamWidget *> runningStreams;

  // Closing the cards of jobs that have ended is a separate matter, and a
  // display one. Walked downwards because closing a card removes two items
  // from the layout underneath the loop.
  for (int i = ui.jobs->count() - 2; i >= 0; i = i - 2) {
    QLayoutItem *item = ui.jobs->itemAt(i);
    QWidget *widget = item == nullptr ? nullptr : item->widget();
    if (widget == nullptr) {
      continue;
    }

    if (auto mount = qobject_cast<MountWidget *>(widget)) {
      if (mount->isRunning) {
        if (mount->getUnmountingError() != "0") {
          // there is failed unmount - quitting fails
          // but loop continues closing what possible
          unmountingFailed = true;
        }
      } else {
        emit mount->closed();
      }
    } else if (auto transfer = qobject_cast<JobWidget *>(widget)) {
      if (!transfer->isRunning) {
        emit transfer->closed();
      }
    } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
      if (stream->isRunning) {
        processActive = true;
        runningStreams << stream;
      } else {
        emit stream->closed();
      }
    }
  }

  if (unmountingFailed) {
    // quitting failed
    // reset to 3 attempts again
    mQuitInfoDelay = 3;

    if (mQuittingErrorMsgBox != NULL) {
      mQuittingErrorMsgBox->hide();
      mQuittingErrorMsgBox = NULL;
    }

    QMessageBox::critical(
        this, "Unmounting failed",
        QString("Some mounts can't be unmounted. Make sure that they are "
                "not used by other programs. You can also try to unmount "
                "them directly from your OS."));

    mAppQuittingStatus = false;
    return;
  }

  if (processActive == false) {
    // no running widget - bye bye - quitting at last
    if (mQuittingErrorMsgBox != NULL) {
      mQuittingErrorMsgBox->hide();
      mQuittingErrorMsgBox = NULL;
    }
    saveQueueFile();
    saveSchedulerFile();
    QApplication::quit();
  } else {
    // something still running we check again a bit later then
    if (mQuittingErrorMsgBox != NULL) {
      const QString waitingFor = describeRunningJobs(runningStreams);
      mQuittingErrorMsgBox->setText(
          waitingFor.isEmpty()
              ? QStringLiteral("Terminating all processes\nbefore quitting, "
                               "please wait.")
              : QStringLiteral("Waiting for these to finish before "
                               "quitting:\n\n%1")
                    .arg(waitingFor));
    }

    QTimer::singleShot(200, Qt::CoarseTimer, this, SLOT(quitApp()));
    ++mQuitInfoDelay;
  }
}

void MainWindow::setTasksButtons() {
  auto items = ui.tasksListWidget->selectedItems();
  if (items.isEmpty()) {
    ui.buttonDeleteTask->setEnabled(false);
    ui.buttonEditTask->setEnabled(false);
    ui.buttonRunTask->setEnabled(false);
    ui.buttonDryrunTask->setEnabled(false);
    ui.buttonAddToQueue->setEnabled(false);
    ui.buttonAddToScheduler->setEnabled(false);
  } else {

    ui.buttonDeleteTask->setEnabled(true);
    ui.buttonEditTask->setEnabled(true);
    ui.buttonRunTask->setEnabled(true);
    ui.buttonDryrunTask->setEnabled(true);
    ui.buttonAddToQueue->setEnabled(true);
    ui.buttonAddToScheduler->setEnabled(true);
  }

  if (ui.tasksListWidget->count() > 1) {
    ui.buttonSortTask->setEnabled(true);
  } else {
    ui.buttonSortTask->setEnabled(false);
  }

  if (items.count() > 1) {
    ui.buttonEditTask->setEnabled(false);
  }

  bool isMount = false;
  bool isRunning = false;
  int isNotRunning = items.count();
  bool isScheduled = false;

  if (items.count() > 0) {

    foreach (auto i, items) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(i);
      JobOptions *jo = item->GetData();

      if (!isScheduled) {
        isScheduled = taskIsScheduled(jo->uniqueId.toString());
      }

      if (jo->operation == JobOptions::Mount) {
        isMount = true;
      }

      int widgetsCount = ui.jobs->count();
      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *widget = ui.jobs->itemAt(j)->widget();

        if (auto transfer = qobject_cast<JobWidget *>(widget)) {
          if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
              (transfer->isRunning)) {
            isRunning = true;
            --isNotRunning;
          } else {

            if ((transfer->getUniqueID() == jo->uniqueId.toString())) {
            }
          }
        }

        if (auto mount = qobject_cast<MountWidget *>(widget)) {
          if ((mount->getUniqueID() == jo->uniqueId.toString()) &&
              (mount->isRunning)) {
            isRunning = true;
            --isNotRunning;
          } else {

            if ((mount->getUniqueID() == jo->uniqueId.toString())) {
            }
          }
        }
      }
    }
  }

  if (isRunning) {
    ui.buttonDeleteTask->setEnabled(false);
    ui.buttonRunTask->setEnabled(false);
    ui.buttonDryrunTask->setEnabled(false);
  }

  if (isNotRunning == 0 && items.count() != 0) {
    ui.buttonStop->setEnabled(true);
  } else {
    ui.buttonStop->setEnabled(false);
  }

  if (isMount) {
    ui.buttonDryrunTask->setEnabled(false);
    ui.buttonAddToQueue->setEnabled(false);
    ui.buttonAddToScheduler->setEnabled(false);
  }

  if (isScheduled) {
    ui.buttonDeleteTask->setEnabled(false);
  }

  return;
}

void MainWindow::setQueueButtons() {

  // Start and Stop belong here too. They used to be set inside each handler,
  // so once the handlers stopped doing it by hand nothing set them at all and
  // the pair could say the opposite of what the queue was doing. Every button
  // on this tab is a reading of the queue, in one place.
  const bool running = JobQueue::instance().isRunning();
  ui.buttonStartQueue->setEnabled(!running);
  ui.buttonStopQueue->setEnabled(running);
  ui.actionStartQueue->setEnabled(!running);
  ui.actionStopQueue->setEnabled(running);

  ui.labelQueueInfoStart->setVisible(running);
  ui.labelQueueInfoStop->setVisible(!running);

  if (ui.queueListWidget->selectedItems().empty()) {

    ui.buttonDownQueue->setEnabled(false);
    ui.buttonUpQueue->setEnabled(false);
    ui.buttonRemoveFromQueue->setEnabled(false);
    ui.actionDownQueue->setEnabled(false);
    ui.actionUpQueue->setEnabled(false);
    ui.actionRemoveFromQueue->setEnabled(false);

    if (mQueueStatus) {

      if (ui.queueListWidget->count() > 1) {
        ui.buttonPurgeQueue->setEnabled(true);
      } else {
        ui.buttonPurgeQueue->setEnabled(false);
      }

      if (ui.queueListWidget->count() > 0) {
        ui.queueListWidget->item(0)->setSelected(false);
      }

    } else {

      if (ui.queueListWidget->count() > 0) {
        ui.buttonPurgeQueue->setEnabled(true);
      } else {
        ui.buttonPurgeQueue->setEnabled(false);
      }
    }
    return;
  }

  if (mQueueStatus) {

    if (ui.queueListWidget->count() > 1) {
      ui.buttonPurgeQueue->setEnabled(true);
    } else {
      ui.buttonPurgeQueue->setEnabled(false);
    }

    if (ui.queueListWidget->currentRow() == 0 ||
        ui.queueListWidget->currentRow() == ui.queueListWidget->count() - 1) {
      ui.buttonDownQueue->setEnabled(false);
      ui.actionDownQueue->setEnabled(false);
    } else {
      ui.buttonDownQueue->setEnabled(true);
      ui.actionDownQueue->setEnabled(true);
    }

    if (ui.queueListWidget->currentRow() == 1 ||
        ui.queueListWidget->currentRow() == 0) {
      ui.buttonUpQueue->setEnabled(false);
      ui.actionUpQueue->setEnabled(false);
    } else {
      ui.buttonUpQueue->setEnabled(true);
      ui.actionUpQueue->setEnabled(true);
    }

    if (ui.queueListWidget->currentRow() == 0) {
      ui.buttonRemoveFromQueue->setEnabled(false);
      ui.actionRemoveFromQueue->setEnabled(false);
    } else {
      ui.buttonRemoveFromQueue->setEnabled(true);
      ui.actionRemoveFromQueue->setEnabled(true);
    }

    if (ui.queueListWidget->count() > 0) {
      ui.queueListWidget->item(0)->setSelected(false);
    }

  } else {

    if (ui.queueListWidget->count() > 0) {
      ui.buttonPurgeQueue->setEnabled(true);
    } else {
      ui.buttonPurgeQueue->setEnabled(false);
    }

    if (ui.queueListWidget->currentRow() == 0) {
      ui.buttonUpQueue->setEnabled(false);
      ui.actionUpQueue->setEnabled(false);
    } else {
      ui.buttonUpQueue->setEnabled(true);
      ui.actionUpQueue->setEnabled(true);
    }

    if (ui.queueListWidget->currentRow() == ui.queueListWidget->count() - 1) {
      ui.buttonDownQueue->setEnabled(false);
      ui.actionDownQueue->setEnabled(false);
    } else {
      ui.buttonDownQueue->setEnabled(true);
      ui.actionDownQueue->setEnabled(true);
    }

    if (ui.queueListWidget->count() > 0) {
      ui.buttonPurgeQueue->setEnabled(true);
    } else {
      ui.buttonPurgeQueue->setEnabled(false);
    }

    ui.buttonRemoveFromQueue->setEnabled(true);
    ui.actionRemoveFromQueue->setEnabled(true);
  }
}

void MainWindow::rcloneGetVersion() {
  bool firstTime = mFirstTime;
  mFirstTime = false;

  QProcess *p = new QProcess();

  QObject::connect(
      p,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus) {
        if (code == 0) {
          QString version = p->readAllStandardOutput().trimmed();

          // The reading of it is the core's (rclone_version.h): what was
          // written out here stripped "rclone v" and "-DEV" by hand, in the
          // middle of a lambda that also raised message boxes, so it could
          // not be tested and could not be asked for without a window. See
          // docs/LAYER-SPLIT.md block 2.
          const RcloneVersion parsed = ParseRcloneVersion(version.toUtf8());
          const QString rclone_version_no = parsed.number;

          qCDebug(rbRemote) << "rclone version" << rclone_version_no << "at"
                            << GetRclone();

          // save current version no in settings
          auto settings = GetSettings();
          settings->setValue("Settings/rcloneVersion", rclone_version_no);

#if defined(Q_OS_WIN32)
          // check if required version
          if (!parsed.atLeast(QStringLiteral("1.50"))) {
            QMessageBox::warning(
                this, "",
                "For mount functionality to work you need "
                "rclone version at least v1.50 "
                "and your current version is v" +
                    rclone_version_no +
                    ". Mount will be disabled. \n\nPlease consider upgrading.");
          };
#endif

          // The three pieces the status bar shows. Picking them out of the
          // output by counting lines and stripping "- " is the core's job
          // too; what is left here is where they are put on screen.
          const QString rclone_info1 =
              QStringLiteral("rclone v%1").arg(parsed.number);
          const QString rclone_info2 = parsed.osLine;
          const QString rclone_info3 = parsed.goLine;

          QFileInfo appBundlePath;
#ifdef Q_OS_MACOS
          if (IsPortableMode()) {

            QFileInfo applicationPath = qApp->applicationFilePath();
            QFileInfo MacOSPath = applicationPath.dir().path();
            QFileInfo ContentsPath = MacOSPath.dir().path();
            appBundlePath = ContentsPath.dir().path();

            mStatusMessage->setText(rclone_info1 + ", " + rclone_info2 + ", " +
                                    rclone_info3);

            mStatusMessage->setToolTip(
                rclone_info1 + " in " +
                QDir::toNativeSeparators(GetRclone().replace(
                    appBundlePath.fileName() + "/Contents/MacOS/../../../",
                    "")) +
                ", " + rclone_info2 + ", " + rclone_info3);

          } else {

            mStatusMessage->setText(rclone_info1 + ", " + rclone_info2 + ", " +
                                    rclone_info3);

            mStatusMessage->setToolTip(
                rclone_info1 + " in " + QDir::toNativeSeparators(GetRclone()) +
                ", " + rclone_info2 + ", " + rclone_info3);
          }
#else
#ifdef Q_OS_WIN
          mStatusMessage->setText(rclone_info1 + ", " +
                                  rclone_info2 + ", " + rclone_info3);


          mStatusMessage->setToolTip(rclone_info1 + " in " +
                                  QDir::toNativeSeparators(GetRclone()) + ", " +
                                  rclone_info2 + ", " + rclone_info3);

#else
          if (IsPortableMode()) {
            QString xdg_config_home = qgetenv("XDG_CONFIG_HOME");
            QString appImageConfigFolder = xdg_config_home.right(xdg_config_home.length()-xdg_config_home.lastIndexOf("/"));

            mStatusMessage->setText(rclone_info1 + ", " +
                                  rclone_info2 + ", " + rclone_info3);

            mStatusMessage->setToolTip(rclone_info1 + " in " +
                                  QDir::toNativeSeparators(GetRclone().replace(appImageConfigFolder + "/..",  "")) + ", " +
                                  rclone_info2 + ", " + rclone_info3);


          } else {
            mStatusMessage->setText(rclone_info1 + ", " +
                                  rclone_info2 + ", " + rclone_info3);

            mStatusMessage->setToolTip(rclone_info1 + " in " +
                                  QDir::toNativeSeparators(GetRclone()) + ", " +
                                  rclone_info2 + ", " + rclone_info3);


         }
#endif
#endif

          rcloneListRemotes();
        } else {
          if (p->error() != QProcess::FailedToStart) {
            if (getConfigPassword(p)) {
              rcloneGetVersion();
            } else {
              close();
            }
            p->deleteLater();
            return;
          }

          if (firstTime) {
            if (p->error() == QProcess::FailedToStart) {
              QMessageBox::information(
                  this, "Error",
                  "Wrong rclone executable or rclone not found!\nPlease select "
                  "its location in next dialog.");
            } else {
              QMessageBox::information(this, "Error",
                                       "Cannot check rclone version!\nPlease "
                                       "verify rclone location.");
            }
            emit ui.preferences->trigger();
          }
        }

        auto settings = GetSettings();

        /// check rclone version

        // get already stored rclone version no
        QString rclone_version_no =
            settings->value("Settings/rcloneVersion").toString();

        // during first run the key might not exist yet
        if (!settings->contains("Settings/checkRcloneUpdates")) {
          // if checkRcloneUpdates does not exist create new key
          settings->setValue("Settings/checkRcloneUpdates", true);
        };

        bool checkRcloneUpdates =
            settings->value("Settings/checkRcloneUpdates").toBool();

        // if check updates enabled in settings
        if (checkRcloneUpdates) {
          QDate last_check;
          QDate current_date = QDate::currentDate();

          if (!settings->contains("Settings/lastRcloneUpdateCheck")) {
            // if lastRcloneUpdateCheck does not exist create new key
            settings->setValue("Settings/lastRcloneUpdateCheck", current_date);
          } else { // read last check date
            last_check =
                QDate::fromString(settings->value("Settings/lastRcloneUpdateCheck").toString(), Qt::ISODate);
          };

          // Which repository to watch is worked out from the binary rather
          // than typed in -- see DetectRcloneRepo. Empty means the flag query
          // has not answered yet, in which case the check waits for the next
          // launch: asking upstream about a fork would offer a download that
          // does not belong to the build in use, every day.
          const QString repo =
              DetectRcloneRepo(RcloneFlagRegistry::instance().flags());

          // dont check if already checked today (once per day only)
          if (!(last_check == current_date) && !repo.isEmpty()) {
            // remmber when last checked
            settings->setValue("Settings/lastRcloneUpdateCheck", current_date.toString(Qt::ISODate));

            QString url =
                QString("https://api.github.com/repos/%1/releases/latest").arg(repo);
            QNetworkAccessManager manager;
            QNetworkReply *reply = manager.get(QNetworkRequest(QUrl(url)));

            QEventLoop event;
            QTimer timeoutTimer;
            timeoutTimer.setSingleShot(true);

            connect(&timeoutTimer, &QTimer::timeout, &event, &QEventLoop::quit);
            connect(reply, &QNetworkReply::finished, &event, &QEventLoop::quit);

            timeoutTimer.start(5000); // 5s timeout
            event.exec();

            if (reply->error() != QNetworkReply::NoError) {
                qWarning() << "Failed to fetch release info:" << reply->errorString();
                reply->deleteLater();
                return;
            }

            QByteArray content = reply->readAll();
            reply->deleteLater();

            QJsonParseError jsonError;
            QJsonDocument document = QJsonDocument::fromJson(content, &jsonError);

            if (jsonError.error == QJsonParseError::NoError) {
              QString latestTag = document.object().value("tag_name").toString();
              latestTag.replace("v", "");
              latestTag.replace("-DEV", "");
              latestTag = latestTag.trimmed();

              unsigned int result = compareVersion(latestTag.toStdString(),
                                                  rclone_version_no.toStdString());
              if (result == 1) {
                  QMessageBox::information(
                      this, "Rclone Update",
                      QString(
                          "<p>New rclone version is available</p>"
                          "<p>You have: v%1<br />New version: v%2</p>"
                          "<p>Visit <a href=\"https://github.com/%3/releases/tag/v%2\">"
                          "download page</a> to upgrade.</p>")
                          .arg(rclone_version_no, latestTag, repo));
              }
            };
          };
        };

        /// check rclone browser version

        // during first run the key might not exist yet
        if (!(settings->contains("Settings/checkRcloneBrowserUpdates"))) {
          // if checkRcloneBrowserUpdates does not exist create new key
          settings->setValue("Settings/checkRcloneBrowserUpdates", true);
        };

        bool checkRcloneBrowserUpdates =
            settings->value("Settings/checkRcloneBrowserUpdates").toBool();

        // if check updates enabled in settings
        if (checkRcloneBrowserUpdates) {
          QDate last_check;
          QDate current_date = QDate::currentDate();

          if (!(settings->contains("Settings/lastRcloneBrowserUpdateCheck"))) {
            // if lastRcloneBrowserUpdateCheck does not exist create new key
            settings->setValue("Settings/lastRcloneBrowserUpdateCheck",
                               current_date);
          } else { // read last check date
            last_check =
                QDate::fromString(settings->value("Settings/lastRcloneBrowserUpdateCheck").toString(), Qt::ISODate);
          };

          // dont check if already checked today (once per day only)
          if (!(last_check == current_date)) {
            // remmber when last checked
            settings->setValue("Settings/lastRcloneBrowserUpdateCheck",
                               current_date.toString(Qt::ISODate));

            // get latest version available
            QString url = "https://api.github.com/repos/totza2010/RcloneBrowser/releases/latest";
            QNetworkAccessManager manager;
            QNetworkReply *reply = manager.get(QNetworkRequest(QUrl(url)));
            QEventLoop event;
            QTimer timeoutTimer;
            timeoutTimer.setSingleShot(true);

            connect(&timeoutTimer, &QTimer::timeout, &event, &QEventLoop::quit);
            connect(reply, &QNetworkReply::finished, &event, &QEventLoop::quit);

            timeoutTimer.start(5000); // 5s timeout
            event.exec();

            if (reply->error() != QNetworkReply::NoError) {
                qWarning() << "Failed to fetch release info:" << reply->errorString();
                reply->deleteLater();
                return;
            }

            QByteArray content = reply->readAll();
            reply->deleteLater();

            QJsonParseError jsonError;
            QJsonDocument document = QJsonDocument::fromJson(
                content, &jsonError); // parse and capture the error flag

            if (jsonError.error == QJsonParseError::NoError) {
              QString latestTag = document.object().value("tag_name").toString();
              latestTag.replace("v", "");
              latestTag.replace("-DEV", "");
              latestTag = latestTag.trimmed();

              unsigned int result = compareVersion(latestTag.toStdString(),
                                                  RCLONE_BROWSER_VERSION);
              // latest version is greater than current
              if (result == 1) {
                QMessageBox::information(
                    this, "",
                    QString(
                        "<p>New RcloneBrowser version is available</p>"
                        "<p>You have: v%1<br />New version: v%2</p>"
                        "<p>Visit <a href=\"https://github.com/totza2010/RcloneBrowser/releases/tag/v%2\">"
                        "download page</a> to upgrade.</p>")
                        .arg(RCLONE_BROWSER_VERSION, latestTag));
              };
            };
          };
        };

        p->deleteLater();
      });

  QObject::connect(
      p, &QProcess::errorOccurred, this, [=](QProcess::ProcessError error) {
        QString errorString =
            QMetaEnum::fromType<QProcess::ProcessError>().valueToKey(error);

        QMessageBox::information(
            this, "Error",
            "Cannot start rclone\n\n Error: " + errorString +
                "\n\nPlease verify rclone excecutable location.");
        emit ui.preferences->trigger();
      });

  UseRclonePassword(p);
  p->start(GetRclone(),
           QStringList() << "version"
                         << "--ask-password=false",
           QIODevice::ReadOnly);
}

void MainWindow::rcloneConfig() {

  // for macOS and Linux we have to take care of possible spaces in rclone and
  // rclone.conf paths by using "" around them
  QString terminalRcloneCmd;
  if (!GetRcloneConf().isEmpty()) {
    terminalRcloneCmd = "\"" + GetRclone() + "\"" + " config" + " --config " +
                        "\"" + GetRcloneConf().at(1) + "\"";
  } else {
    terminalRcloneCmd = "\"" + GetRclone() + "\"" + " config";
  }

#if defined(Q_OS_WIN32) && (QT_VERSION < QT_VERSION_CHECK(5, 7, 0))
  QProcess::startDetached(GetRclone(), QStringList()
                                           << "config" << GetRcloneConf());
  return;
#else

  QProcess *p = new QProcess(this);

  QObject::connect(p,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   this, [=](int code, QProcess::ExitStatus) {
                     if (code == 0) {
                       emit rcloneListRemotes();
                     }
                     p->deleteLater();
                   });
#endif

#if defined(Q_OS_WIN32)
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
  p->setCreateProcessArgumentsModifier(
      [](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NEW_CONSOLE;
        args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
      });
  p->setProgram(GetRclone());
  p->setArguments(QStringList() << "config" << GetRcloneConf());
#endif

#elif defined(Q_OS_MACOS)
  auto tmp = new QFile("/tmp/rclone_config.command");
  tmp->open(QIODevice::WriteOnly);
  QTextStream(tmp) << "#!/bin/sh\n" << terminalRcloneCmd << "\n";
  tmp->close();
  tmp->setPermissions(QFileDevice::ReadUser | QFileDevice::WriteUser |
                      QFileDevice::ExeUser | QFileDevice::ReadGroup |
                      QFileDevice::ExeGroup | QFileDevice::ReadOther |
                      QFileDevice::ExeOther);
  p->setProgram("open");
  p->setArguments(QStringList() << tmp->fileName());
#else
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  QString terminal = env.value("TERMINAL");
  if (terminal.isEmpty()) {
    terminal = QStandardPaths::findExecutable("gnome-terminal");
    if (terminal.isEmpty()) {
      terminal = QStandardPaths::findExecutable("xfce4-terminal");
      if (terminal.isEmpty()) {
        terminal = QStandardPaths::findExecutable("xterm");
        if (terminal.isEmpty()) {
          terminal = QStandardPaths::findExecutable("x-terminal-emulator");
          if (terminal.isEmpty()) {
            terminal = QStandardPaths::findExecutable("konsole");
            if (terminal.isEmpty()) {
              QMessageBox::critical(this, "Error",
                                    "Not sure how to launch terminal!\n"
                                    "Please set path to terminal executable in "
                                    "$TERMINAL environment variable.",
                                    QMessageBox::Ok);
              return;
            }
          }
        }
      }
    }
  }

  p->setArguments(QStringList() << "-e" << terminalRcloneCmd);
  p->setProgram(terminal);
#endif

#if !defined(Q_OS_WIN32) || (QT_VERSION >= QT_VERSION_CHECK(5, 7, 0))
  UseRclonePassword(p);
  p->start(QIODevice::NotOpen);
#endif
}

// Asks rclone what remotes there are. The answer comes back through
// RemoteRegistry's signals, wired up once in the constructor.
void MainWindow::rcloneListRemotes() { RemoteRegistry::instance().refresh(); }

// Draws the remotes tab from RemoteRegistry. Nothing here asks rclone
// anything: this used to be one lambda that ran the process, split its
// output, chose an icon size, worked out a dark-mode suffix and built the
// rows, and the only part of that a daemon could reuse was none of it.
void MainWindow::drawRemotes() {

  ui.remotes->clear();

  auto settings = GetSettings();
  QString mIconsLayout = settings->value("Settings/iconsLayout").toString();

  {
    {
          QStyle *style = qApp->style();

          bool darkModeIni = settings->value("Settings/darkModeIni").toBool();
          QString iconSize = settings->value("Settings/iconSize").toString();
          QString iconsColour =
              settings->value("Settings/iconsColour").toString();

          // Drawn from RemoteRegistry, which is what asked rclone and what
          // read the answer. Splitting "name: type" by hand here also split
          // it wrongly -- it insisted on exactly two parts, so a type with a
          // colon in it made the remote disappear. See docs/LAYER-SPLIT.md
          // block 2.
          for (const Remote &remote : RemoteRegistry::instance().remotes()) {
            const QString name = remote.name;
            QString type = remote.type;
            QString tooltip = "type: " + type + "\n\nname: " + name;

            QString img_add = "";
            int size;

            // medium scale by default
            double darkModeIconScale = 1.333;
            double lightModeiconScale = 2;
            // to avoid "variable not used" compiler error
            if (darkModeIconScale == lightModeiconScale) {
            };

            // set icons scale based on iconSize value
            if (iconSize == "S") {
              lightModeiconScale = 3;
              darkModeIconScale = 2;
            }

            if (iconSize == "M") {
              lightModeiconScale = 4;
              darkModeIconScale = 2.666;
            }

            if (iconSize == "L") {
              lightModeiconScale = 6;
              darkModeIconScale = 4;
            }

            if (iconSize == "XL") {
              lightModeiconScale = 8;
              darkModeIconScale = 5.333;
            }

            if (iconSize == "XXL") {
              lightModeiconScale = 15;
              darkModeIconScale = 10;
            }

            // disable scaling - all is fusion now
            // let's leave scaling logic for now
            darkModeIconScale = lightModeiconScale;

#if !defined(Q_OS_MACOS)
            // _inv only for dark mode
            // we use darkModeIni to apply mode active at startup
            if (darkModeIni) {
              if (iconsColour == "white") {
                img_add = "_inv";
              } else {
                img_add = "";
              }
            } else {
              img_add = "";
            }
#if defined(Q_OS_WIN)
            // on Windows dark theme changes PM_ListViewIconSize size
            // so we have to adjust
            if (darkModeIni) {
              size = darkModeIconScale *
                     style->pixelMetric(QStyle::PM_ListViewIconSize);
            } else {
              size = lightModeiconScale *
                     style->pixelMetric(QStyle::PM_ListViewIconSize);
            }
#else
             // for Linux/BSD PM_ListViewIconSize stays the same
             size = lightModeiconScale * style->pixelMetric(QStyle::PM_ListViewIconSize);
#endif
#else
             QString sysInfo = QSysInfo::productVersion();
             // dark mode on older macOS
             if (sysInfo == "10.9" ||
                 sysInfo == "10.10" ||
                 sysInfo == "10.11" ||
                 sysInfo == "10.12" ||
                 sysInfo == "10.13") {

               // on older macOS we also have to adjust icon size per mode
               if (darkModeIni) {
                 size = darkModeIconScale * style->pixelMetric(QStyle::PM_ListViewIconSize);
                 if (iconsColour == "white") {
                   img_add = "_inv";
                 } else {
                   img_add = "";
                 }
               } else {
                 size = lightModeiconScale * style->pixelMetric(QStyle::PM_ListViewIconSize);
                 img_add = "";
               }

             } else {
               // for macOS > 10.13 native dark mode does not change IconSize base
               size = 1.5 * lightModeiconScale * style->pixelMetric(QStyle::PM_ListViewIconSize);
               if (iconsColour == "white") {
                  img_add = "_inv";
               } else {
                   img_add = "";
               }
             }
#endif
            ui.remotes->setIconSize(QSize(size, size));

            if (mIconsLayout == "tiles") {
              ui.remotes->setViewMode(QListWidget::IconMode);
              // disable drag and drop
              ui.remotes->setMovement(QListView::Static);
              // always adjust icons after the window is resized
              ui.remotes->setResizeMode(QListView::Adjust);
              ui.remotes->setWrapping(true);
              ui.remotes->setGridSize(QSize(size + 20, size + 40));
              ui.remotes->setSpacing(10);
              ui.remotes->setTextElideMode(Qt::ElideMiddle);
            }
            if (mIconsLayout == "longlist") {
              ui.remotes->setViewMode(QListWidget::ListMode);
              ui.remotes->setResizeMode(QListView::Adjust);
              ui.remotes->setWrapping(false);
              ui.remotes->setGridSize(QSize(size + 800, size + 20));
            }
            if (mIconsLayout == "list") {
              ui.remotes->setViewMode(QListWidget::ListMode);
              ui.remotes->setResizeMode(QListView::Adjust);
              ui.remotes->setWrapping(true);
              ui.remotes->setGridSize(QSize(size + 100, size + 20));
              ui.remotes->setSpacing(10);
            }

            QString path = ":media/images/remotes_icons/" +
                           type.replace(' ', '_') + img_add + ".png";
            QIcon icon(QFile(path).exists()
                           ? path
                           : ":media/images/remotes_icons/unknown" + img_add +
                                 ".png");

            QListWidgetItem *item = new QListWidgetItem(icon, name);
            item->setData(Qt::UserRole, type);
            item->setData(Qt::UserRole + 1, name);
            item->setToolTip(tooltip);
            ui.remotes->addItem(item);
          }
    }
    ui.open->setEnabled(false);
  }

  refreshRemoteActivity();
}

namespace {

// "8s", "4m 12s", "2h 05m". Seconds stop mattering once there are hours.
QString DurationText(qint64 ms) {
  const qint64 total = ms / 1000;
  if (total < 60) {
    return QString("%1s").arg(total);
  }
  if (total < 3600) {
    return QString("%1m %2s").arg(total / 60).arg(total % 60, 2, 10, QChar('0'));
  }
  return QString("%1h %2m")
      .arg(total / 3600)
      .arg((total % 3600) / 60, 2, 10, QChar('0'));
}

// The lines of the tooltip for one run: when it began, when it ended, how
// long that was and how it went.
QString RunDetails(const QString &heading, const JobRunRecord &run) {
  if (run.requestId.isEmpty()) {
    return heading + ": never";
  }
  const QString format = "yyyy-MM-dd HH:mm:ss";
  QString text = heading + ": " + run.taskName;
  text += "\n    started:   " +
          QDateTime::fromMSecsSinceEpoch(run.startedAt).toString(format);
  if (run.finishedAt > 0) {
    text += "\n    finished:  " +
            QDateTime::fromMSecsSinceEpoch(run.finishedAt).toString(format);
    text += "\n    took:      " + DurationText(run.finishedAt - run.startedAt);
  } else {
    text += "\n    finished:  still running";
  }
  text += "\n    result:    " + run.state;
  text += "\n    sent:      " + FormatBytes(run.bytes);
  if (run.transfers > 0) {
    text += QString(" in %1 file(s)").arg(run.transfers);
  }
  return text;
}

} // namespace

// Puts under each remote when it was last uploaded to, and in its tooltip
// the whole of it: started, finished, how long, how it ended, and the same
// for the last download.
//
// Kept apart from drawRemotes() so that a transfer ending can update the
// labels in place. Redrawing the list would do it too, and would also throw
// away whichever remote was selected at the time.
void MainWindow::refreshRemoteActivity() {
  const bool tiles = ui.remotes->viewMode() == QListWidget::IconMode;

  for (int i = 0; i < ui.remotes->count(); ++i) {
    QListWidgetItem *item = ui.remotes->item(i);
    const QString name = item->data(Qt::UserRole + 1).toString();
    const QString type = item->data(Qt::UserRole).toString();

    const JobRunRecord up = RunHistory::lastUploadTo(name);
    const JobRunRecord down = RunHistory::lastDownloadFrom(name);

    QString label = name;
    if (!up.requestId.isEmpty()) {
      const QDateTime started = QDateTime::fromMSecsSinceEpoch(up.startedAt);
      // An upward arrow and a middle dot, by number rather than typed into
      // the source, so they do not depend on how this file is encoded.
      const QString dot = QString(" ") + QChar(0x00B7) + " ";
      QString line = QString(QChar(0x2191)) + " " +
                     started.toString("d MMM HH:mm");
      if (up.finishedAt > 0) {
        line += dot + DurationText(up.finishedAt - up.startedAt);
      } else {
        line += dot + "running";
      }
      // Said only when it did not go well: "finished" on every remote is
      // noise, and the ones that failed are the ones worth seeing.
      if (up.finishedAt > 0 && up.state != QLatin1String("finished")) {
        line += dot + up.state;
      }
      // How much went up that time. Left off when nothing did, rather than
      // saying "0 B" under a remote that was only checked against.
      if (up.bytes > 0) {
        line += dot + FormatBytes(up.bytes);
      }
      label += (tiles ? "\n" : "    ") + line;
    }
    item->setText(label);

    item->setToolTip("type: " + type + "\nname: " + name + "\n\n" +
                     RunDetails("last upload", up) + "\n\n" +
                     RunDetails("last download", down));
  }

  if (tiles) {
    // Room for the second line, which the grid was never sized for.
    ui.remotes->setWordWrap(true);
    const QSize grid = ui.remotes->gridSize();
    const int wanted = ui.remotes->iconSize().height() + 40 +
                       ui.remotes->fontMetrics().lineSpacing() * 2;
    if (grid.height() < wanted) {
      ui.remotes->setGridSize(
          QSize(qMax(grid.width(), ui.remotes->fontMetrics().horizontalAdvance(
                                       "^ 30 MMM 00:00 - 00m 00s ") +
                                       12),
                wanted));
    }
  }
}

bool MainWindow::getConfigPassword(QProcess *p) {
  QString output = p->readAllStandardError().trimmed();
  if (output.indexOf("RCLONE_CONFIG_PASS") > 0) {
    bool ok;
    QString password = QInputDialog::getText(
        this, qApp->applicationDisplayName(),
        "Enter password for .rclone.conf configuration file:",
        QLineEdit::Password, QString(), &ok);
    if (ok) {
      SetRclonePassword(password);
      return true;
    }
  } else if (output.indexOf("unknown command \"listremotes\"") > 0) {
    QMessageBox::critical(this, qApp->applicationDisplayName(),
                          "It seems rclone version you are using is too "
                          "old.\nPlease upgrade to the latest version");
    return false;
  }
  return false;
}

bool MainWindow::canClose() {
  if (mJobCount == 0) {
    return true;
  }

  bool wasVisible = isVisible();

  ui.tabs->setCurrentIndex(1);
  showNormal();

  int button = QMessageBox::question(
      this, "Rclone Browser",
      QString("There are %1 job(s) running.\n"
              "\nDo you want to stop them and quit?")
          .arg(mJobCount),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

  if (!wasVisible) {
    hide();
  }

  if (button == QMessageBox::Yes) {
    // make sure terminated job is not removed from the queue
    // we make close process aware that it is quitting
    mAppQuittingStatus = true;
    // Nothing new from the queue once quitting has begun.
    JobQueue::instance().setDrivesItself(false);

    // Each attempt counts its own delay. Without this a second attempt never
    // reaches 3 and never puts up the "terminating" notice, so a slow quit
    // looks like a frozen window.
    mQuitInfoDelay = 0;

    int widgetsCount = ui.jobs->count();
    for (int i = widgetsCount - 2; i >= 0; i = i - 2) {
      QWidget *widget = ui.jobs->itemAt(i)->widget();
      if (auto mount = qobject_cast<MountWidget *>(widget)) {
        if (mount->isRunning) {
          emit mount->cancel();
        } else {
          emit mount->closed();
        }

      } else if (auto transfer = qobject_cast<JobWidget *>(widget)) {
        if (transfer->isRunning) {
          emit transfer->cancel();
        } else {
          emit transfer->closed();
        }
      } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
        if (stream->isRunning) {
          emit stream->cancel();
        } else {
          emit stream->closed();
        }
      }
    }
    return true;
  }
  return false;
}

void MainWindow::closeEvent(QCloseEvent *ev) {
  if (mCloseToTray && isVisible()) {
#ifdef Q_OS_MACOS
    osxHideDockIcon();
#endif
    mSystemTray->show();
    hide();
    ev->ignore();
    return;
  }

  if (canClose()) {
    // quitApp() will wait for everything to finish
    quitApp();
    ev->ignore();
  } else {
    ev->ignore();
  }
}

void MainWindow::restoreSchedulersFromFile() {
  // make sure that tasks are already listed so we can cross check

  // AppCore read the file; this only builds a row for each schedule it
  // found. Reading and drawing were the same act before, which is why the
  // schedules could not be listed without a window to list them in.
  for (const Schedule &schedule : SchedulerStore::instance().schedules()) {
    // A scheduler whose task has since been deleted is skipped rather than
    // restored pointing at nothing.
    if (ListOfJobOptions::getInstance()->find(schedule.taskId)) {
      addScheduler("", "", schedule.toArgs());
    }
  }

  refreshSchedulerView();
}

// The one place the Scheduler tab, its two labels and its two buttons are
// written.
//
// This same paragraph was spelled out at nineteen call sites, and they did
// not all spell it the same way -- the short form "Scheduler (2)" when the
// scheduler is stopped, the long "Scheduler (2)>>(1)" when it is running.
// Which one a given site used depended on which one the person editing it
// happened to copy. Restoring on startup, for instance, wrote the long form
// unconditionally, and was only corrected a moment later by the code that
// switches a stopped scheduler off.
//
// The rule was never in doubt; it just had nowhere to live. See
// docs/SCHEDULER-MOVE.md block 1.
void MainWindow::refreshSchedulerView() {
  const bool schedulerRunning = SchedulerStore::instance().isRunning();

  // Counted rather than tallied. A running total of something already on
  // screen is a second copy of the truth, and the two drift: every place
  // that added a schedule had to remember to add one here too.
  const int schedules = schedulerWidgets().size();

  ui.tabs->setTabText(4, schedulerRunning
                             ? QString("Scheduler (%1)>>(%2)")
                                   .arg(schedules)
                                   .arg(mRunningSchedulersCount)
                             : QString("Scheduler (%1)").arg(schedules));

  ui.buttonStartScheduler->setEnabled(!schedulerRunning);
  ui.buttonStopScheduler->setEnabled(schedulerRunning);

  ui.labelSchedulerInfoStart->setVisible(schedulerRunning);
  ui.labelSchedulerInfoStop->setVisible(!schedulerRunning);
}

// The clock is AppCore's. This redraws the countdown on every card when it
// ticks, and finds the card a run belongs to when one is fired.
//
// Two clocks would each start the schedule that came due, so this window no
// longer looks for itself. See docs/LAYER-SPLIT.md.
void MainWindow::watchAppCore() {
  // A run taken out of the queue, from here or from anywhere else, is news
  // for the schedule card it belongs to. It was told here, at each of the
  // window's three buttons, so a run taken out through the API was news to
  // nobody.
  QObject::connect(&JobQueue::instance(), &JobQueue::removed, this,
                   [this](const QString &requestId) {
                     notifySchedulers(requestId, "removed from the queue", -1);
                   });

  mSchedulerShownRunning = SchedulerStore::instance().isRunning();
  QObject::connect(&SchedulerStore::instance(), &SchedulerStore::changed, this,
                   [this]() {
                     if (mSavingSchedules) {
                       return; // this window's own save
                     }
                     // Not in the middle of whatever caused it: a card may
                     // be what is running right now.
                     QTimer::singleShot(0, this,
                                        [this]() { followSchedulerStore(); });
                   });

  QObject::connect(&AppCore::instance(), &AppCore::ticked, this, [this]() {
    for (SchedulerWidget *widget : schedulerWidgets()) {
      widget->refreshNextRun();
    }
  });

  QObject::connect(&AppCore::instance(), &AppCore::scheduleFired, this,
                   [this](const QString &scheduleId, const QString &requestId) {
                     for (SchedulerWidget *widget : schedulerWidgets()) {
                       if (widget->getSchedulerId() == scheduleId) {
                         // The card has to know the id of the run that was
                         // started, or it will ignore every piece of news
                         // about it -- see SchedulerWidget::updateTaskStatus.
                         widget->adoptRun(requestId);
                         break;
                       }
                     }
                   });

  QObject::connect(&AppCore::instance(), &AppCore::scheduleHeld, this,
                   [this](const QString &scheduleId, const QString &reason) {
                     for (SchedulerWidget *widget : schedulerWidgets()) {
                       if (widget->getSchedulerId() == scheduleId) {
                         widget->showHeld(reason);
                         break;
                       }
                     }
                   });
}

QList<SchedulerWidget *> MainWindow::schedulerWidgets() const {
  QList<SchedulerWidget *> found;
  // Backwards and two at a time, because every schedule is followed by a
  // separator line in the same layout. Nothing about a schedule requires
  // that; it is how the tab is drawn, and it is the reason the list of
  // schedules cannot be read by anything that is not this window.
  for (int j = ui.schedulers->count() - 2; j >= 0; j = j - 2) {
    if (auto *scheduler = qobject_cast<SchedulerWidget *>(
            ui.schedulers->itemAt(j)->widget())) {
      found.append(scheduler);
    }
  }
  return found;
}

bool MainWindow::taskIsScheduled(const QString &taskId) const {
  for (SchedulerWidget *scheduler : schedulerWidgets()) {
    if (scheduler->getSchedulerTaskId() == taskId) {
      return true;
    }
  }
  return false;
}

void MainWindow::notifySchedulers(const QString &requestId,
                                  const QString &status, int runningDelta) {
  // A schedule keeps what it is told only if the run is the one it asked for
  // (see SchedulerWidget::updateTaskStatus), so telling all of them is the
  // same as picking the right one -- and the log now says which happened.
  bool owned = false;
  for (SchedulerWidget *scheduler : schedulerWidgets()) {
    scheduler->updateTaskStatus(requestId, status);
    if (scheduler->getSchedulerRequestId() == requestId) {
      owned = true;
    }
  }

  // Once, not once for every schedule that matched. Request ids are unique,
  // so the two only differ if something has already gone wrong -- and then
  // counting twice hides it rather than showing it.
  if (owned) {
    mRunningSchedulersCount += runningDelta;
  }
  refreshSchedulerView();
}

void MainWindow::refreshQueueView() {
  ListOfJobOptions *store = ListOfJobOptions::getInstance();
  const QString running = JobQueue::instance().runningRequestId();

  // Redrawing must not move the user's selection, or the buttons that act on
  // "the selected row" would act on whatever landed there.
  const int wasSelected = ui.queueListWidget->currentRow();

  ui.queueListWidget->clear();

  for (const QueueEntry &entry : JobQueue::instance().entries()) {
    JobOptions *jo = store->find(entry.taskId);
    if (jo == nullptr) {
      continue; // the queue drops these itself; do not draw a ghost
    }

    QIcon icon = mUploadIcon;
    if (jo->jobType == JobOptions::JobType::Download) {
      icon = jo->operation == JobOptions::Mount ? mMountIcon : mDownloadIcon;
    }

    QString name = jo->description;
    if (jo->operation == JobOptions::Mount && jo->mountAutoStart) {
      name += "(autostart)";
    }

    // No "(*Sch)" here. In the task list it means "a schedule points at this
    // task"; on a queue row it meant "this run came from the schedule" --
    // a different thing wearing the same badge. One meaning, in the one place
    // it belongs.

    auto *item = new JobOptionsListWidgetItem(jo, icon, name, entry.requestId);
    if (entry.requestId == running) {
      item->setBackground(Qt::darkGreen);
    }
    ui.queueListWidget->addItem(item);
  }

  if (wasSelected >= 0 && wasSelected < ui.queueListWidget->count()) {
    ui.queueListWidget->setCurrentRow(wasSelected);
  }

  const bool taskRunning = JobQueue::instance().taskIsRunning();
  const int total = JobQueue::instance().count();
  if (!JobQueue::instance().isRunning()) {
    ui.tabs->setTabText(3, total == 0 ? QString("Queue")
                                      : QString("Queue (%1)").arg(total));
  } else {
    ui.tabs->setTabText(3, QString("Queue (%1)>>(%2)")
                               .arg(total - (taskRunning ? 1 : 0))
                               .arg(taskRunning ? 1 : 0));
  }

  setQueueButtons();
}

void MainWindow::addTasksToQueue() {
  // AppCore has already read the stored queue. Everything that used to be
  // built here -- the rows, their icons, the "(*Sch)" marker, the tab text --
  // is drawn by refreshQueueView() from the queue itself. See
  // docs/QUEUE-MOVE.md block 8.
  refreshQueueView();

  // Schedulers still want to know that a run of theirs is waiting.
  for (const QueueEntry &entry : JobQueue::instance().entries()) {
    notifySchedulers(entry.requestId, "in the queue", 1);
  }

  // The words themselves; which of the two shows is setQueueButtons's answer.
  ui.labelQueueInfoStop->setText("Queue is not running.");
  ui.labelQueueInfoStart->setText("Queue is running.");

  // Every button on this tab is a reading of the queue, so it is read once,
  // in the one place that does it. Setting them here as well is what left
  // Start clickable and Stop greyed out while the queue was going: this runs
  // after setQueueButtons() and simply overwrote its answer.
  setQueueButtons();
}

void MainWindow::listTasks() {

  ui.tasksListWidget->clear();

  // make tasks list flow (wrap) in its window
  ui.tasksListWidget->setViewMode(QListWidget::ListMode);
  ui.tasksListWidget->setResizeMode(QListView::Adjust);
  ui.tasksListWidget->setSpacing(5);
  ui.tasksListWidget->setWrapping(true);

  ui.queueListWidget->setViewMode(QListWidget::ListMode);
  ui.queueListWidget->setResizeMode(QListView::Adjust);
  ui.queueListWidget->setSpacing(5);
  ui.queueListWidget->setWrapping(true);

  // enable drag and drop reordering (there is no persistence of order
  // implemented yet)
  // ui.tasksListWidget->setDragDropMode(QAbstractItemView::InternalMove);

  auto settings = GetSettings();
  bool sortTask = settings->value("Settings/sortTask").toBool();
  if (sortTask) {
    //    ui.actionSortTask->setIcon(sortZAIcon);
    //    ui.buttonSortTask->setToolTip("Sort Descending");
    ui.tasksListWidget->setSortingEnabled(true);
    ui.tasksListWidget->sortItems(Qt::AscendingOrder);
  } else {
    //    ui.actionSortTask->setIcon(sortAZIcon);
    //    ui.buttonSortTask->setToolTip("Sort Ascending");
    ui.tasksListWidget->setSortingEnabled(true);
    ui.tasksListWidget->sortItems(Qt::DescendingOrder);
  }

  ListOfJobOptions *ljo = ListOfJobOptions::getInstance();

  for (JobOptions *jo : ljo->getTasks()) {

    QIcon jobIcon;
    QString taskNameDisplay;

    if (jo->jobType == JobOptions::JobType::Download) {
      if (jo->operation == JobOptions::Mount) {
        jobIcon = mMountIcon;
      } else {
        jobIcon = mDownloadIcon;
      }
    }
    if (jo->jobType == JobOptions::JobType::Upload) {
      jobIcon = mUploadIcon;
    }

    if (jo->operation == JobOptions::Mount) {
      if (jo->mountAutoStart) {
        taskNameDisplay = jo->description + " (*auto)";
      } else {
        taskNameDisplay = jo->description;
      }
    } else {
      taskNameDisplay = jo->description;
    }

    JobOptionsListWidgetItem *item = new JobOptionsListWidgetItem(
        jo, jobIcon, taskNameDisplay, "uniqueID_placeholder_task");
    ui.tasksListWidget->addItem(item);
  }

  ui.buttonDeleteTask->setEnabled(false);
  ui.buttonEditTask->setEnabled(false);
  ui.buttonRunTask->setEnabled(false);
  ui.buttonStop->setEnabled(false);
  ui.buttonDryrunTask->setEnabled(false);
  ui.buttonAddToQueue->setEnabled(false);
  ui.buttonAddToScheduler->setEnabled(false);

  if (ui.tasksListWidget->count() > 1) {
    ui.buttonSortTask->setEnabled(true);
  } else {
    ui.buttonSortTask->setEnabled(false);
  }

  // A task the scheduler points at is marked in the task list, and the
  // schedule is told the task's name has changed. Cut away with block 9 by
  // mistake and put back: the marker is how somebody sees, in the list they
  // are about to delete from, that a schedule depends on this one.
  for (int i = 0; i < ui.tasksListWidget->count(); ++i) {
    auto *item =
        static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(i));
    JobOptions *task = item->GetData();

    for (SchedulerWidget *scheduler : schedulerWidgets()) {
      if (scheduler->getSchedulerTaskId() != task->uniqueId.toString()) {
        continue;
      }

      // The schedule reads the name by id now, so this only nudges what is
      // already on screen.
      scheduler->updateTaskName(task->description);

      if (!item->text().endsWith(QStringLiteral(" (*Sch)"))) {
        item->setText(task->description + QStringLiteral(" (*Sch)"));
      }
      break;
    }
  }

  // The queue tab is a picture of the queue, so a task being renamed,
  // re-iconed or deleted needs one thing: draw it again. What stood here
  // rebuilt each row by hand and took entries out for tasks that had gone,
  // which the queue already does for itself. See docs/QUEUE-MOVE.md block 9.
  refreshQueueView();

  ui.queueListWidget->setFocus();
  setQueueButtons();
  ui.tasksListWidget->setFocus();
  setTasksButtons();
  saveSchedulerFile();

} // MainWindow::listTasks()

// Takes the task itself, not the row that happens to be showing it.
//
// The body only ever reached through the widget item to call GetData(), so
// the parameter was a list widget for no reason -- and that was enough to
// stop anything without a window from starting a job. See docs/API.md S1.
void MainWindow::runItem(JobOptions *jo, const QString &transferMode,
                         const QString &requestId, bool dryrun) {

  QMutexLocker locker(&mRunItemMutex);


  if (jo == nullptr)
    return;

  // if more than n jobs let's delete some old inactive one

  int widgetsCount = ui.jobs->count();

  if ((widgetsCount - 2) / 2 > 75) {

    // find the oldest inactive job

    QDateTime dt = QDateTime::currentDateTime();
    QDateTime widgetStartDateTime = dt;
    int remove = 0;
    bool foundOldest = false;

    for (int i = widgetsCount - 2; i >= 0; i = i - 2) {

      QWidget *widget = ui.jobs->itemAt(i)->widget();

      if (auto transfer = qobject_cast<JobWidget *>(widget)) {

        if (!(transfer->isRunning)) {
          widgetStartDateTime = transfer->getStartDateTime();
          foundOldest = true;
        }

      } else if (auto mount = qobject_cast<MountWidget *>(widget)) {
        if (!(mount->isRunning)) {
          widgetStartDateTime = mount->getStartDateTime();
          foundOldest = true;
        }
      } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
        if (!(stream->isRunning)) {
          widgetStartDateTime = stream->getStartDateTime();
          foundOldest = true;
        }
      }

      if (dt > widgetStartDateTime) {
        dt = widgetStartDateTime;
        remove = i;
      }

    } //  for (int i

    if (foundOldest) {
      // remove the oldest from jobs
      QWidget *widget = ui.jobs->itemAt(remove)->widget();

      if (auto transfer = qobject_cast<JobWidget *>(widget)) {
        emit transfer->closed();
      } else if (auto mount = qobject_cast<MountWidget *>(widget)) {
        emit mount->closed();
      } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
        emit stream->closed();
      } else {
      }
    }
  }

  // running items have darkGreen background
  for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
    JobOptionsListWidgetItem *item =
        static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(k));
    JobOptions *joTasks = item->GetData();
    if (joTasks->uniqueId.toString() == jo->uniqueId.toString()) {
      ui.tasksListWidget->item(k)->setBackground(Qt::darkGreen);
    }
  }

  if (jo->operation != JobOptions::Mount) {
    // transfer
    jo->dryRun = dryrun;
    QStringList args = jo->getOptions();

    QString info;
    QString operation;

    if (int(jo->operation) == 1)
      operation = "Copy";
    if (int(jo->operation) == 2)
      operation = "Move";
    if (int(jo->operation) == 3)
      operation = "Sync";
    if (jo->operation == JobOptions::Bisync)
      operation = "Bisync";

    if (dryrun) {
      info = QString("Dry run, task: \"%1\", %2 from %3")
                 .arg(jo->description)
                 .arg(operation.toLower())
                 .arg(jo->source);
    } else {
      if (transferMode == "queue") {
        info = QString("Queue task: \"%1\", %2 from %3")
                   .arg(jo->description)
                   .arg(operation)
                   .arg(jo->source);
      } else {

        info = QString("Task: \"%1\", %2 from %3")
                   .arg(jo->description)
                   .arg(operation)
                   .arg(jo->source);
      }
    }

    // check if run item is from scheduler

    bool transferModeSch = false;
    for (SchedulerWidget *scheduler : schedulerWidgets()) {
      if (requestId == scheduler->getSchedulerRequestId()) {
        transferModeSch = true;
      }
    }

    if (transferMode == "scheduler" || transferModeSch) {

      // check if not already running
      int widgetsCount = ui.jobs->count();
      bool alreadyRunning = false;
      for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
        QWidget *transferWidget = ui.jobs->itemAt(j)->widget();
        if (auto transfer = qobject_cast<JobWidget *>(transferWidget)) {
          if ((transfer->getUniqueID() == jo->uniqueId.toString()) &&
              (transfer->isRunning)) {
            alreadyRunning = true;
            break;
          }
        }
      }

      QString schedulerTaskStatus;
      if (alreadyRunning) {
        schedulerTaskStatus = "already running";
        mRunningSchedulersCount--;
        refreshSchedulerView();

      } else {
        info = QString("Scheduled task: \"%1\", %2 from %3")
                   .arg(jo->description)
                   .arg(operation)
                   .arg(jo->source);
        addTransfer(info, jo->source, jo->dest, args, jo->uniqueId.toString(),
                    transferMode, requestId);
        schedulerTaskStatus = "running";
      }

      notifySchedulers(requestId, schedulerTaskStatus);

    } else {

      addTransfer(info, jo->source, jo->dest, args, jo->uniqueId.toString(),
                  transferMode, requestId);
    }

  } else {
    // mount

    // Built by the task, not here -- see JobOptions::getMountOptions().
    const QStringList args = jo->getMountOptions();

    addNewMount(jo->source, jo->dest, jo->remoteType, args, jo->mountScript,
                jo->uniqueId.toString(), "Mounting task: " + jo->description);
  }
}

void MainWindow::editSelectedTask() {

  auto items = ui.tasksListWidget->selectedItems();

  // remember which item we edit
  int selection = (ui.tasksListWidget->selectionModel()->currentIndex()).row();

  foreach (auto i, items) {

    JobOptionsListWidgetItem *item = static_cast<JobOptionsListWidgetItem *>(i);

    JobOptions *jo = item->GetData();
    bool isDownload = (jo->jobType == JobOptions::Download);
    QString remoteType = (jo->remoteType);
    QString remoteMode = (jo->remoteMode);

    QString jobType = "";

    if (jo->jobType == JobOptions::Download) {
      if (jo->operation == JobOptions::Mount) {
        jobType = "Mount";
      } else {
        jobType = "Download";
      }
    }
    if (jo->jobType == JobOptions::Upload) {
      jobType = "Upload";
    }

    QString remote = isDownload ? jo->source : jo->dest;
    QString path = isDownload ? jo->dest : jo->source;
    // qDebug() << "remote:" + remote;
    // qDebug() << "path:" + path;

    if (jobType == "Download" || jobType == "Upload") {

      QStringList empty;
      TransferDialog td(isDownload, false, remote, path, jo->isFolder,
                        remoteType, remoteMode, false, empty, this, jo, true);
      td.exec();

    } else {
      if (jobType == "Mount") {
        MountDialog md(remote, path, remoteType, remoteMode, this, jo, true);
        md.exec();
      }
    }
  }

  // restore the selection to help user keep track of what s/he was doing
  ui.tasksListWidget->setCurrentItem(ui.tasksListWidget->item(selection));
  ui.tasksListWidget->setFocus();
  setTasksButtons();

  // restore active tasks colours
  int widgetsCount = ui.jobs->count();
  for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
    JobOptionsListWidgetItem *item =
        static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(k));

    JobOptions *joTasks = item->GetData();

    for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
      QWidget *widget = ui.jobs->itemAt(j)->widget();

      if (auto transfer = qobject_cast<JobWidget *>(widget)) {
        if ((transfer->getUniqueID() == joTasks->uniqueId.toString()) &&
            (transfer->isRunning)) {
          ui.tasksListWidget->item(k)->setBackground(Qt::darkGreen);
        }
      }

      if (auto mount = qobject_cast<MountWidget *>(widget)) {
        if ((mount->getUniqueID() == joTasks->uniqueId.toString()) &&
            (mount->isRunning)) {
          ui.tasksListWidget->item(k)->setBackground(Qt::darkGreen);
        }
      }
    }
  }

  // edit mode on the TransferDialog suppresses the usual Accept buttons
  // and the Save Task button closes it... so there is nothing more to do here
}

// The name is kept: the queue is still saved whole on every change, it just
// no longer goes to queue.conf. See docs/PLAN.md 6.8.
bool MainWindow::saveQueueFile(void) {

  QMutexLocker locker(&mSaveQueueFileMutex);

  QList<QueueEntry> entries;
  for (int i = 0; i < ui.queueListWidget->count(); ++i) {
    auto *jobItem =
        static_cast<JobOptionsListWidgetItem *>(ui.queueListWidget->item(i));

    QueueEntry entry;
    entry.taskId = jobItem->GetData()->uniqueId.toString();
    entry.requestId = jobItem->GetRequestId();
    entries.append(entry);
  }

  const bool ok = QueueStore::save(entries);
  JobQueue::instance().load();
  return ok;
}

bool MainWindow::saveSchedulerFile(void) {

  QMutexLocker locker(&mSaveSchedulerFileMutex);

  // The window still holds the schedules -- they are the widgets on the tab
  // -- but it no longer writes them. It hands them over and the store is
  // what saves, so anything else that wants to know what the schedules are
  // can ask the store rather than this window. See docs/SCHEDULER-MOVE.md
  // block 6.
  //
  // The order the layout holds them in is the order the file is written in,
  // and restoring depends on it -- schedulerWidgets() keeps that order.
  QList<Schedule> schedules;
  for (SchedulerWidget *scheduler : schedulerWidgets()) {
    schedules.append(Schedule::fromArgs(scheduler->getSchedulerParameters()));
  }

  mSavingSchedules = true;
  const bool ok = SchedulerStore::instance().setAll(schedules);
  mSavingSchedules = false;
  return ok;
}

// The other direction, which did not exist.
//
// This window holds the schedules as the cards on its tab and, whenever one
// is edited, writes all of them over whatever the store has. That was the
// whole arrangement while the window was the only thing that could change a
// schedule. With the API able to, a schedule made from the web page would
// be in the store and not on the tab -- and the next card edited here would
// write the tab over the store and delete it without a word.
//
// So when the store changes and it was not this window that changed it, the
// tab is compared with the store, and rebuilt from it if they differ. What
// is compared is what a schedule *is* -- which task, when, switched on or
// not -- and not what its last run did, which the clock writes all day and
// the cards hear about by another road.
void MainWindow::followSchedulerStore() {
  const auto whatItIs = [](const Schedule &s) {
    return QStringList{s.id,
                       s.name,
                       s.taskId,
                       QString::number(s.active),
                       QString::number(s.dailyMode),
                       QString::number(s.cronMode),
                       QString::number(s.monday) + QString::number(s.tuesday) +
                           QString::number(s.wednesday) +
                           QString::number(s.thursday) +
                           QString::number(s.friday) +
                           QString::number(s.saturday) +
                           QString::number(s.sunday),
                       QString::number(s.hour * 60 + s.minute),
                       s.cron,
                       QString::number(s.executionMode)}
        .join(QLatin1Char('\x1f'));
  };

  QStringList shown;
  for (SchedulerWidget *widget : schedulerWidgets()) {
    shown << whatItIs(Schedule::fromArgs(widget->getSchedulerParameters()));
  }
  QStringList stored;
  for (const Schedule &schedule : SchedulerStore::instance().schedules()) {
    // The tab does not show a schedule whose task is gone; see
    // restoreSchedulersFromFile().
    if (ListOfJobOptions::getInstance()->find(schedule.taskId)) {
      stored << whatItIs(schedule);
    }
  }
  shown.sort();
  stored.sort();

  if (shown != stored) {
    qCDebug(rbSched) << "the schedules were changed from outside the window;"
                     << "redrawing" << stored.size();
    for (SchedulerWidget *widget : schedulerWidgets()) {
      // Each card is followed by its separator line in the layout.
      const int at = ui.schedulers->indexOf(widget);
      QLayoutItem *after = ui.schedulers->itemAt(at + 1);
      QWidget *line = after != nullptr ? after->widget() : nullptr;

      // Cut off first: a card being taken away must not announce that it
      // was closed, because closing is how a card asks to be saved.
      widget->disconnect();
      ui.schedulers->removeWidget(widget);
      widget->deleteLater();
      if (qobject_cast<QFrame *>(line) != nullptr &&
          qobject_cast<SchedulerWidget *>(line) == nullptr) {
        ui.schedulers->removeWidget(line);
        line->deleteLater();
      }
    }
    restoreSchedulersFromFile();
    ui.noSchedulesAvailable->setVisible(ui.schedulers->count() == 2);
    // Made afresh, the cards do not know the scheduler is off.
    mSchedulerShownRunning = true;
  }

  // The switch for the whole scheduler is in the store as well.
  const bool running = SchedulerStore::instance().isRunning();
  if (running != mSchedulerShownRunning) {
    mSchedulerShownRunning = running;
    for (SchedulerWidget *widget : schedulerWidgets()) {
      if (running) {
        widget->startScheduler();
      } else {
        // Stopped from somewhere else -- the page, the API. The core's pause
        // calls nothing off, and the card does not either.
        widget->stopScheduler(false);
      }
    }
  }
  refreshSchedulerView();
}

void MainWindow::addSavedTransfer(const QString &uniqueId, bool dryRun,
                                  bool addToQueue) {

  QMutexLocker locker(&mMutex);

  // keep for future use
  if (dryRun) {
  }

  // The task comes from the store, not from whichever row of the list widget
  // happens to hold it -- the queue file records a task id, and looking that
  // id up should not depend on the tasks tab having been built.
  JobOptions *joTask = ListOfJobOptions::getInstance()->find(uniqueId);
  if (joTask == nullptr) {
    return;
  }


  if (!addToQueue) {
    // run immediately
    runItem(joTask, "task", QUuid::createUuid().toString(), false);
    return;
  }

  // Into the queue. The queue gives the run its id, saves itself, tells the
  // view to redraw and decides whether this is the moment to start it -- all
  // of which stood written out here. See docs/QUEUE-MOVE.md block 10.
  JobQueue::instance().enqueue(joTask->uniqueId.toString(), false, QString(), "window");
}

void MainWindow::addTransfer(const QString &message, const QString &source,
                             const QString &dest, const QStringList &args,
                             const QString &uniqueId,
                             const QString &transferMode,
                             const QString &requestId) {

  // The job owns the process, the remote control and the log; the card only
  // shows what the job reports. See docs/API.md S2.
  //
  // The card is not made here: JobRegistry announces the job and the handler
  // for that makes one. That way a job the queue starts gets a card too.
  JobRegistry::instance().start(
      JobKind::Transfer, args, JobDescription{message, source, dest}, uniqueId,
      transferMode, requestId);
}

void MainWindow::addJobCard(RunningJob *job) {
  auto widget = new JobWidget(job);

  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  //!!!  QObject::connect(  widget, &JobWidget::finished
  QObject::connect(
      widget, &JobWidget::finished, this,
      [=](const QString &info, const QString &jobFinalStatus) {
        QMutexLocker locker(&mMutex);

        if (mNotifyFinishedTransfers) {
          mLastFinished = widget;
#if defined(Q_OS_WIN)
          mSystemTray->showMessage(
              "Rclone Browser - transfer " + jobFinalStatus, info,
              QIcon(":media/images/program_icons/rclone-browser512.png"));
#else
#if defined(Q_OS_MACOS)
          MacOsNotification::Display(
              "Rclone Browser - transfer " + jobFinalStatus, info);
#else
          mSystemTray->showMessage("Rclone Browser - transfer " + jobFinalStatus,
                                  info, QSystemTrayIcon::Information);
#endif
#endif
        }
#ifdef RB_HAVE_MULTIMEDIA
        QMediaPlayer *mPlayer = nullptr;

        if (mSoundNotif) {
            if (!mPlayer) {
                mPlayer = new QMediaPlayer(this);
            }
            mPlayer->setSource(QUrl("qrc:/media/sounds/notification-sound.wav"));
            mPlayer->setLoops(1);
            mPlayer->play();
        }
#endif

        --mTransferJobCount;

        if (mTransferJobCount == 0) {

      // allow entering sleep
#if defined(Q_OS_WIN)
          SetThreadExecutionState(ES_CONTINUOUS);
#endif
#if defined(Q_OS_MACOS)
          mMacOsPowerSaving->resumePowerSaving();
#endif
          // The script for this moment is ScriptRunner's, and it hears
          // the job ending from JobRegistry rather than from here.
        }

        if (--mJobCount == 0) {
          ui.tabs->setTabText(1, "Jobs");
        } else {
          ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
        }

        ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
        ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                             (ui.jobs->count() - 2) / 2);

        // transfer finished - remove darkGreen from tasks list
        auto transfer = qobject_cast<JobWidget *>(widget);
        for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
          JobOptionsListWidgetItem *item =
              static_cast<JobOptionsListWidgetItem *>(
                  ui.tasksListWidget->item(k));
          JobOptions *jo = item->GetData();
          if (transfer->getUniqueID() == jo->uniqueId.toString()) {

            ui.tasksListWidget->item(k)->setBackground(QBrush());
            break;
          }
        }

        // if job finished try to run next one from the queue
        // only when not quitting, queue is active and there are tasks in the
        // queue and there is no running other task

        // The queue moves itself on now: it hears the job end from
        // JobRegistry, drops its head entry and gives the next one its turn.
        // What stood here was that decision written out by hand, together
        // with the rows and the tab text refreshQueueView() draws instead.

        setTasksButtons();

        // notify schedulers about finished task
        // jobFinalStatus = stopped, error, finished
        notifySchedulers(transfer->getRequestId(), jobFinalStatus, -1);

        // if queue was stopped task terminated but still in the queue
        // then scheduled task is "in the queue" not "stopped"
        // we notify schedulers what is still in the queue

        if (mQueueStatus == false) {
          int itemsCount = ui.queueListWidget->count();
          if (itemsCount > 0) {
            JobOptionsListWidgetItem *item_queue =
                static_cast<JobOptionsListWidgetItem *>(
                    ui.queueListWidget->item(0));

            // The run did not really end: the queue was stopped, so it is
            // waiting again rather than over. Only the schedule that owns it
            // and only when the entry at the head is that same run.
            notifySchedulers(item_queue->GetRequestId(), "in the queue",
                             transfer->getRequestId() ==
                                     item_queue->GetRequestId()
                                 ? 1
                                 : 0);
          }
        }

        // job status changed so we have to sort jobs list

        sortJobs();
      });

  QObject::connect(widget, &JobWidget::closed, this, [=]() {
    if (widget == mLastFinished) {
      mLastFinished = nullptr;
    }

    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;

    // The job outlives its card by design, so closing the card is also what
    // says the job is no longer wanted. Without this the registry would grow
    // for the life of the process.
    JobRegistry::instance().forget(job);

    int _jobsCount = (ui.jobs->count() - 2) / 2;
    ui.buttonSortByTime->setEnabled(_jobsCount > 1);
    ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

    //    sortJobs();

    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                         (ui.jobs->count() - 2) / 2);
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);
  ++mTransferJobCount;

  int _jobsCount = (ui.jobs->count() - 2) / 2;
  ui.buttonSortByTime->setEnabled(_jobsCount > 1);
  ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

  sortJobs();

  // prevent OS sleep when transfer running
#if defined(Q_OS_WIN)
  SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED |
                          ES_AWAYMODE_REQUIRED);
#endif
#if defined(Q_OS_MACOS)
  mMacOsPowerSaving->suspendPowerSaving();
#endif

  // The script for a transfer starting is ScriptRunner's; it hears the
  // start from JobRegistry.

  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));

  ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
  ui.buttonCleanNotRunning->setEnabled(mJobCount != (ui.jobs->count() - 2) / 2);


  ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
  ui.buttonCleanNotRunning->setEnabled(mJobCount != (ui.jobs->count() - 2) / 2);

  // job status changed so we have to sort jobs list
  sortJobs();
}

//  runs Script
void MainWindow::addNewMount(const QString &remote, const QString &folder,
                             const QString &remoteType, const QStringList &args,
                             const QString &script, const QString &uniqueId,
                             const QString &info) {

  if (remoteType == "") {
  }

  QStringList argsFinal = args;

  // get default mount options
  auto settings = GetSettings();
  QString opt = settings->value("Settings/mount").toString();

  argsFinal << SplitRcloneOptions(opt);

  argsFinal << GetRcloneConf();

  // The remote-control login is generated inside the job, along with
  // everything else that has to stay out of the argument list and therefore
  // out of a saved task. See docs/API.md S10.
  const QString screenInfo =
      info.isEmpty() ? QString("%1 on %2").arg(remote, folder) : info;

  // Said while the job is being started, so the handler that makes a card
  // for mounts started elsewhere leaves this one to the lines below -- which
  // know the script, as that handler would not yet.
  mStartingMount = true;
  RunningJob *job = JobRegistry::instance().start(
      JobKind::Mount, argsFinal, JobDescription{screenInfo, remote, folder},
      uniqueId, QStringLiteral("mount"), QUuid::createUuid().toString());
  mStartingMount = false;
  job->setMountScript(script);

  addMountCard(job, remote, folder, script);
}

// The card for a mount. Split from addNewMount() so that a mount started by
// something other than this window -- a saved task run from the web page, the
// API, a schedule -- gets one too. It used to be made only here, so such a
// mount was up and running with nothing in the window to show it or take it
// down.
// A serve or a stream: a job that runs until it is stopped, like a mount,
// and has nothing to do with the queue, the tasks or keeping the machine
// awake for a transfer.
void MainWindow::addServingCard(RunningJob *job) {
  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }
  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));

  auto widget = new JobWidget(job);
  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);

  const auto counted = [this]() {
    const int jobsCount = (ui.jobs->count() - 2) / 2;
    ui.buttonSortByTime->setEnabled(jobsCount > 1);
    ui.buttonSortByStatus->setEnabled(jobsCount > 1);
    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount != jobsCount);
  };
  counted();

  QObject::connect(widget, &JobWidget::finished, this, [this, counted]() {
    if (--mJobCount == 0) {
      ui.tabs->setTabText(1, "Jobs");
    } else {
      ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
    }
    counted();
    sortJobs();
  });

  QObject::connect(widget, &JobWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    // The job outlives the card; closing the card says it is not wanted.
    JobRegistry::instance().forget(job);
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
    counted();
  });

  sortJobs();
}

void MainWindow::addMountCard(RunningJob *job, const QString &remote,
                              const QString &folder, const QString &script) {
  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));

  auto widget = new MountWidget(job, remote, folder, script);

  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);

  int _jobsCount = (ui.jobs->count() - 2) / 2;
  ui.buttonSortByTime->setEnabled(_jobsCount > 1);
  ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

  QObject::connect(widget, &MountWidget::finished, this, [=]() {
    if (--mJobCount == 0) {
      ui.tabs->setTabText(1, "Jobs");
    } else {
      ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
    }

    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                         (ui.jobs->count() - 2) / 2);

    // mount finished - we remove darkGreen from task list
    auto mount = qobject_cast<MountWidget *>(widget);
    for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(k));
      JobOptions *jo = item->GetData();
      if (mount->getUniqueID() == jo->uniqueId.toString()) {

        ui.tasksListWidget->item(k)->setBackground(QBrush());
      }
    }
    setTasksButtons();
    sortJobs();
  });

  QObject::connect(widget, &MountWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;

    // Same as a transfer card: the job outlives the card, so closing the
    // card is what says the job is no longer wanted.
    JobRegistry::instance().forget(job);

    int _jobsCount = (ui.jobs->count() - 2) / 2;
    ui.buttonSortByTime->setEnabled(_jobsCount > 1);
    ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                         (ui.jobs->count() - 2) / 2);

    setTasksButtons();
  });


  ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
  ui.buttonCleanNotRunning->setEnabled(mJobCount != (ui.jobs->count() - 2) / 2);
  sortJobs();
}

void MainWindow::addScheduler(const QString &taskId, const QString &taskName,
                              const QStringList &args) {

  if (ui.schedulers->count() == 2) {
    ui.noSchedulesAvailable->hide();
  }

  auto widget = new SchedulerWidget(taskId, taskName, args);

  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  QObject::connect(widget, &SchedulerWidget::closed, this, [=]() {
    ui.schedulers->removeWidget(widget);
    ui.schedulers->removeWidget(line);
    widget->deleteLater();
    delete line;

    // The test that used to stand here chose between two spellings of the
    // tab text and nothing else, so with one place writing the tab there is
    // nothing left for it to decide.
    refreshSchedulerView();

    saveSchedulerFile();
    if (ui.schedulers->count() == 2) {
      ui.noSchedulesAvailable->show();
    }
    QTimer::singleShot(0, this, SLOT(listTasks()));
  });

  QObject::connect(widget, &SchedulerWidget::save, this,
                   [=]() { saveSchedulerFile(); });

  QObject::connect(widget, &SchedulerWidget::stopTask, this, [=]() {
    QMutexLocker locker(&mStopTaskMutex);
    mDoNotSort = true;
    QString requestID = widget->getSchedulerRequestId();

    // stop if running
    int widgetsCount = ui.jobs->count();
    for (int j = widgetsCount - 2; j >= 0; j = j - 2) {
      QWidget *widget = ui.jobs->itemAt(j)->widget();

      if (auto transfer = qobject_cast<JobWidget *>(widget)) {

        if (requestID == transfer->getRequestId()) {

          if (transfer->isRunning) {
            emit transfer->cancel();

            //               mRunningSchedulersCount--;
            refreshSchedulerView();

            if (ui.queueListWidget->count() > 0) {
              for (int i = 0; i < ui.queueListWidget->count(); i++) {

                JobOptionsListWidgetItem *item_queue =
                    static_cast<JobOptionsListWidgetItem *>(
                        ui.queueListWidget->item(i));

                if (item_queue->GetRequestId() == requestID) {

                  ui.queueListWidget->takeItem(i);
                  saveQueueFile(); // tell the queue before any count is read

                  break;
                }
              }
            }
          }
        }
      }
    }

    // The schedule is being stopped, so its queued run goes with it. The
    // queue takes the entry out and the view follows; the tab text it used to
    // work out by hand is drawn from the queue now.
    for (const QueueEntry &entry : JobQueue::instance().entries()) {
      if (entry.requestId != requestID) {
        continue;
      }
      JobQueue::instance().remove(requestID);
      widget->updateTaskStatus(requestID, "removed from the queue");
      mRunningSchedulersCount--;
      refreshSchedulerView();
      break;
    }

    mDoNotSort = false;
    sortJobs();
  });

  QObject::connect(widget, &SchedulerWidget::editTask, this, [=]() {
    QString taskID = widget->getSchedulerTaskId();

    for (int k = 0; k < ui.tasksListWidget->count(); k = k + 1) {
      JobOptionsListWidgetItem *item =
          static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(k));
      JobOptions *joTasks = item->GetData();

      if (taskID == joTasks->uniqueId.toString()) {

        bool isDownload = (joTasks->jobType == JobOptions::Download);
        QString remoteType = (joTasks->remoteType);
        QString remoteMode = (joTasks->remoteMode);

        QString remote = isDownload ? joTasks->source : joTasks->dest;
        QString path = isDownload ? joTasks->dest : joTasks->source;

        QStringList empty;
        TransferDialog td(isDownload, false, remote, path, joTasks->isFolder,
                          remoteType, remoteMode, false, empty, this, joTasks,
                          true);
        td.exec();
        break;
      }
    }
  });

  // The Run button takes the same road as the clock. All of this used to be
  // written out here -- find the task, mint an id, queue it or start it --
  // which was a second implementation of "run this schedule", and two of
  // those is one too many whichever is right today. See
  // docs/LAYER-SPLIT.md.
  QObject::connect(widget, &SchedulerWidget::runTask, this, [=]() {
    QMutexLocker locker(&mMutex);
    mDoNotSort = true;

    // When quitting -- waiting for mounts to come down -- nothing new starts.
    if (mAppQuittingStatus) {
      qCDebug(rbSched) << "run refused: the application is quitting";
      mDoNotSort = false;
      return;
    }

    QString reason;
    const QString requestId =
        AppCore::instance().runNow(widget->getSchedulerId(), &reason);

    if (requestId.isEmpty()) {
      // Said out loud, because somebody who has just pressed a button is
      // owed an answer. The clock's refusals go to the card instead; this
      // one was asked for.
      QMessageBox::warning(this, "Warning",
                           QString("This schedule did not start.\n\n%1.")
                               .arg(reason));
      widget->showHeld(reason);
    } else {
      widget->adoptRun(requestId);
      mRunningSchedulersCount++;
      refreshSchedulerView();
    }

    mDoNotSort = false;
    sortJobs();
  });

  ui.schedulers->insertWidget(0, widget);
  ui.schedulers->insertWidget(1, line);
}

void MainWindow::addStream(const QString &remote, const QString &stream,
                           const QString &remoteType) {
  auto player = new QProcess();
  auto rclone = new QProcess();
  rclone->setStandardOutputProcess(player);

  QObject::connect(
      player,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int status, QProcess::ExitStatus) {
        player->deleteLater();
        if (status != 0 && player->error() == QProcess::FailedToStart) {
          QMessageBox::critical(
              this, "Error",
              QString("Failed to start '%1' player process").arg(stream));
          auto settings = GetSettings();
          settings->remove("Settings/streamConfirmed");
        }
      });

  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));

  ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
  ui.buttonCleanNotRunning->setEnabled(mJobCount != (ui.jobs->count() - 2) / 2);

  auto settings = GetSettings();
  QString opt = settings->value("Settings/mount").toString();
  QString driveSharedMode = settings->value("Settings/remoteMode").toString();

  QStringList args;

  args << "cat";

  args << remote;

  if (remoteType == "drive") {

    if (driveSharedMode == "shared") {
      args << "--drive-shared-with-me";
    }

    if (driveSharedMode == "trash") {
      args << "--drive-trashed-only";
    }
  };

  args << GetDefaultOptionsList("defaultRcloneOptions");

  args << GetRcloneConf();

  auto widget = new StreamWidget(rclone, player, remote, stream, args);

  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  QObject::connect(widget, &StreamWidget::finished, this, [=]() {
    if (--mJobCount == 0) {
      ui.tabs->setTabText(1, "Jobs");
    } else {
      ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
    }

    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                         (ui.jobs->count() - 2) / 2);
    sortJobs();
  });

  QObject::connect(widget, &StreamWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }

    int _jobsCount = (ui.jobs->count() - 2) / 2;
    ui.buttonSortByTime->setEnabled(_jobsCount > 1);
    ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

    ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
    ui.buttonCleanNotRunning->setEnabled(mJobCount !=
                                         (ui.jobs->count() - 2) / 2);
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);

  int _jobsCount = (ui.jobs->count() - 2) / 2;
  ui.buttonSortByTime->setEnabled(_jobsCount > 1);
  ui.buttonSortByStatus->setEnabled(_jobsCount > 1);

  QStringList streamPrefsList = SplitRcloneOptions(stream);

  QString streamCmd = streamPrefsList.takeAt(0);
  QStringList streamArgs = streamPrefsList;

  // SECURITY: the player is the user's program; it needs none of the secrets.
  player->setProcessEnvironment(UserProgramEnvironment());
  player->start(streamCmd, streamArgs, QProcess::ReadOnly);

  UseRclonePassword(rclone);
  rclone->start(GetRclone(), QStringList() << args, QProcess::WriteOnly);

  ui.buttonStopAllJobs->setEnabled(mTransferJobCount != 0);
  ui.buttonCleanNotRunning->setEnabled(mJobCount != (ui.jobs->count() - 2) / 2);

  sortJobs();
}

void MainWindow::slotCloseTab(int index) {

  // only when last remote tab is closed return to remote list tab
  // only when closing current tab
  if (ui.tabs->currentIndex() == index) {

    if (ui.tabs->count() == 6) {
      if (index == 5) {
        ui.tabs->setCurrentIndex(0);
      }
    } else {

      if (ui.tabs->count() == 7) {
        ui.tabs->setCurrentIndex(5);
      }
    }
  }
}

void MainWindow::sortJobs() {

  //  bool mJobsTimeSortOrder = false;
  //  bool mJobsStatusSortOrder = false;
  //  QString mJobsSort = "byDate";

  //  QMutexLocker locker(&mMutex);

  QMutexLocker locker(&mJobsSortMutex);

  // don't sort when quitting or stopping all transfers
  if (mAppQuittingStatus) {
    return;
  }
  if (mDoNotSort) {
    return;
  }

  int widgetsCount = ui.jobs->count();
  int move = 0;
  QDateTime dt;
  QDateTime widgetStartDateTime;
  QString widgetStatus = 0;
  QString ws;

  for (int i = 0; i < (widgetsCount - 2) / 2 - 1; i = i + 1) {

    for (int j = widgetsCount - 4; j >= i * 2; j = j - 2) {

      QWidget *widget = ui.jobs->itemAt(j)->widget();

      if (auto transfer = qobject_cast<JobWidget *>(widget)) {
        widgetStartDateTime = transfer->getStartDateTime();
        widgetStatus = transfer->getStatus();

      } else if (auto mount = qobject_cast<MountWidget *>(widget)) {
        widgetStartDateTime = mount->getStartDateTime();
        widgetStatus = mount->getStatus();

      } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
        widgetStartDateTime = stream->getStartDateTime();
        widgetStatus = stream->getStatus();
      }

      if (mJobsSort == "byDate") {
        if (j == widgetsCount - 4) {
          move = j;
          dt = widgetStartDateTime;
        } else {
          if (mJobsTimeSortOrder) {
            if (dt > widgetStartDateTime) {
              move = j;
              dt = widgetStartDateTime;
            }
          } else {
            if (dt < widgetStartDateTime) {
              move = j;
              dt = widgetStartDateTime;
            }
          }
        }
      }

      if (mJobsSort == "byStatus") {

        if (j == widgetsCount - 4) {
          move = j;
          ws = widgetStatus;
        } else {
          if (mJobsStatusSortOrder) {
            if (ws > widgetStatus) {
              move = j;
              ws = widgetStatus;
            }
          } else {
            if (ws < widgetStatus) {
              move = j;
              ws = widgetStatus;
            }
          }
        }
      }

    } // for (int j

    // move to top
    QWidget *widget = ui.jobs->itemAt(move)->widget();
    QWidget *widget_line = ui.jobs->itemAt(move + 1)->widget();
    auto line = qobject_cast<QFrame *>(widget_line);

    if (auto transfer = qobject_cast<JobWidget *>(widget)) {
      ui.jobs->removeWidget(transfer);
      ui.jobs->removeWidget(line);
      ui.jobs->insertWidget(i * 2, transfer);
      ui.jobs->insertWidget(i * 2 + 1, line);
    } else if (auto mount = qobject_cast<MountWidget *>(widget)) {
      ui.jobs->removeWidget(mount);
      ui.jobs->removeWidget(line);
      ui.jobs->insertWidget(i * 2, mount);
      ui.jobs->insertWidget(i * 2 + 1, line);
    } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
      ui.jobs->removeWidget(stream);
      ui.jobs->removeWidget(line);
      ui.jobs->insertWidget(i * 2, stream);
      ui.jobs->insertWidget(i * 2 + 1, line);
    } else {
      //
      break;
    }
  } //  for (int i

  return;
}
