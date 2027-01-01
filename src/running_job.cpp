#include "debug_log.h"
#include "running_job.h"
#include <QPointer>
#include "utils.h"

#include <QDir>
#include <QMetaEnum>

RunningJob::RunningJob(JobKind kind, const QStringList &args,
                       const JobDescription &description, const QString &taskId,
                       const QString &transferMode, const QString &requestId,
                       QObject *parent)
    : QObject(parent), mKind(kind),
      // A transfer gets its remote control turned on here rather than at the
      // call site: every transfer wants progress, and one whose progress came
      // from somewhere else would be a second mechanism to keep working. Port
      // 0 lets rclone pick a free one and announce it, which avoids reserving
      // a port that something else could take between the check and the bind.
      //
      // A mount brings its own: the port is part of the saved task, because
      // unmounting on Windows has to reach the same one every time -- there
      // is nobody to read an announcement back to after a restart.
      //
      // And it is asked to state its totals when it finishes, because the
      // remote control cannot be asked after rclone has gone. See
      // ApplyFinalTotalsLine().
      mArgs(kind == JobKind::Transfer
                ? args + QStringList{QStringLiteral("--rc"),
                                     QStringLiteral("--rc-addr=localhost:0")} +
                      FinalTotalsFlags(args)
                : args),
      mDescription(description), mTaskId(taskId), mTransferMode(transferMode),
      mRequestId(requestId) {}

bool RunningJob::isDryRun() const {
  for (const QString &arg : mArgs) {
    // "-n" is rclone's short form. "--dry-run=false" is somebody saying no.
    if (arg == QLatin1String("--dry-run") || arg == QLatin1String("-n") ||
        arg == QLatin1String("--dry-run=true")) {
      return true;
    }
  }
  return false;
}

QStringList SourceCountArgs(const QStringList &jobArgs) {
  static const QStringList kinds = {QStringLiteral("copy"), QStringLiteral("sync"),
                                    QStringLiteral("move")};
  if (jobArgs.size() < 3 || !kinds.contains(jobArgs.at(0))) {
    return {};
  }
  // What decides which files there are, and how they are listed. Each takes
  // a value unless it is in `alone`.
  static const QStringList filters = {
      QStringLiteral("--include"),      QStringLiteral("--exclude"),
      QStringLiteral("--filter"),       QStringLiteral("--include-from"),
      QStringLiteral("--exclude-from"), QStringLiteral("--filter-from"),
      QStringLiteral("--files-from"),   QStringLiteral("--files-from-raw"),
      QStringLiteral("--min-size"),     QStringLiteral("--max-size"),
      QStringLiteral("--min-age"),      QStringLiteral("--max-age"),
      QStringLiteral("--max-depth"),    QStringLiteral("--exclude-if-present"),
      QStringLiteral("--ignore-case"),  QStringLiteral("--fast-list"),
      QStringLiteral("--drive-shared-with-me"), QStringLiteral("--drive-trashed-only")};
  static const QStringList alone = {
      QStringLiteral("--ignore-case"), QStringLiteral("--fast-list"),
      QStringLiteral("--drive-shared-with-me"), QStringLiteral("--drive-trashed-only")};

  QStringList args{QStringLiteral("size"), QStringLiteral("--json"), jobArgs.at(1)};
  for (int i = 3; i < jobArgs.size(); ++i) {
    const QString &arg = jobArgs.at(i);
    const QString name = arg.section(QLatin1Char('='), 0, 0);
    if (!filters.contains(name)) {
      continue;
    }
    args << arg;
    if (!arg.contains(QLatin1Char('=')) && !alone.contains(name) && i + 1 < jobArgs.size()) {
      args << jobArgs.at(++i);
    }
  }
  return args;
}

bool JobKindIsQuestion(JobKind kind) {
  return kind == JobKind::About || kind == JobKind::Size ||
         kind == JobKind::Tree;
}

QString JobKindToString(JobKind kind) {
  switch (kind) {
  case JobKind::Transfer:
    return QStringLiteral("transfer");
  case JobKind::Mount:
    return QStringLiteral("mount");
  case JobKind::Stream:
    return QStringLiteral("stream");
  case JobKind::Check:
    return QStringLiteral("check");
  case JobKind::Dedupe:
    return QStringLiteral("dedupe");
  case JobKind::Export:
    return QStringLiteral("export");
  case JobKind::Tree:
    return QStringLiteral("tree");
  case JobKind::Size:
    return QStringLiteral("size");
  case JobKind::Link:
    return QStringLiteral("link");
  case JobKind::About:
    return QStringLiteral("about");
  case JobKind::Cleanup:
    return QStringLiteral("cleanup");
  case JobKind::Mkdir:
    return QStringLiteral("mkdir");
  case JobKind::Rename:
    return QStringLiteral("rename");
  case JobKind::Delete:
    return QStringLiteral("delete");
  case JobKind::Serve:
    return QStringLiteral("serve");
  }
  return QStringLiteral("transfer");
}

RunningJob::~RunningJob() {
  if (mRc) {
    mRc->stop();
  }
}

QString RunningJob::finalStatus() const {
  switch (mState) {
  case JobState::Finished:
    // A mount that exits cleanly has been unmounted. The log has always said
    // so and the word is worth keeping.
    return mKind == JobKind::Mount ? QStringLiteral("unmounted")
                                   : QStringLiteral("finished");
  case JobState::Error:
    return QStringLiteral("error");
  case JobState::Stopped:
    return QStringLiteral("stopped");
  case JobState::Running:
    break;
  }
  return QString();
}

QStringList RunningJob::displayCommand() const {
  return RedactArgs(GetRcloneCmd(mArgs));
}

bool RunningJob::start() {
  mProcess = new QProcess(this);
  mProcess->setProcessChannelMode(QProcess::MergedChannels);

  mRcUser = GenerateRcCredential(10);
  mRcPass = GenerateRcCredential(22);

  // Only a transfer has figures worth polling. A mount serves core/stats too,
  // but it reports the traffic of a filesystem rather than the progress of
  // anything, and the card has never shown it.
  if (mKind == JobKind::Transfer) {
    mRc = new RcClient(this);
    QObject::connect(mRc, &RcClient::statsReceived, this,
                     [this](const JobStats &stats) {
                       mStats = stats;
                       mStats.sourceFiles = mSourceFiles;
                       emit statsUpdated(mStats);
                     });
    QObject::connect(mRc, &RcClient::unavailable, this,
                     &RunningJob::progressUnavailable);
  }

  // A question's answer goes to whoever asked; a log of it would be a file
  // with no history row to find it by. See JobKindIsQuestion().
  if (JobLogWriter::isEnabled() && !JobKindIsQuestion(mKind)) {
    // args[0] is the rclone subcommand ("copy", "sync", "move").
    // transferMode is often empty and describes the queue, not the operation.
    // The redacted form is what gets written; the log outlives the window.
    mLog.begin(mArgs.value(0), mTaskId, RedactArgs(mArgs));
  }

  QObject::connect(mProcess, &QProcess::readyRead, this,
                   &RunningJob::handleOutput);
  QObject::connect(
      mProcess,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [this](int exitCode, QProcess::ExitStatus status) {
        mCrashed = status != QProcess::NormalExit;
        handleFinished(exitCode);
      });

  // A process that never starts emits errorOccurred and never emits
  // finished, so without this the job would sit in Running for the life of
  // the application -- and so would the card showing it.
  QObject::connect(mProcess, &QProcess::errorOccurred, this,
                   [this](QProcess::ProcessError error) {
                     if (error != QProcess::FailedToStart || !isRunning()) {
                       return;
                     }
                     emit outputLine(QStringLiteral("could not start %1: %2")
                                         .arg(GetRclone(),
                                              mProcess->errorString()));
                     handleFinished(1);
                   });

  qCDebug(rbJob) << "running" << GetRclone() << "with" << mArgs.size()
                 << "arguments, kind=" << JobKindToString(mKind);

  UseRclonePassword(mProcess);
  UseRcCredentials(mProcess, mRcUser, mRcPass);

  // Held locally because handleFinished() clears the member, and on Windows a
  // missing executable reports FailedToStart from inside start() itself -- so
  // mProcess can already be null by the time start() returns.
  QProcess *process = mProcess;
  if (!mEnvironment.isEmpty()) {
    // On top of what is already set -- the config password and the
    // remote-control login -- not instead of it.
    QProcessEnvironment environment = process->processEnvironment();
    if (environment.isEmpty()) {
      environment = QProcessEnvironment::systemEnvironment();
    }
    for (auto it = mEnvironment.cbegin(); it != mEnvironment.cend(); ++it) {
      environment.insert(it.key(), it.value());
    }
    process->setProcessEnvironment(environment);
  }
  process->start(GetRclone(), mArgs + GetRcloneConf(), QIODevice::ReadOnly);
  mEverStarted = isRunning();
  if (mKind == JobKind::Transfer && mEverStarted) {
    countSource();
  }

  // Deliberately not waitForStarted(): that spins the event loop, which would
  // let the first lines of output be emitted before the caller has had a
  // chance to connect to them. A failure to start arrives through
  // errorOccurred instead, which needs no waiting.
  return isRunning();
}

// How many files the source has, asked of rclone beside the transfer.
// rclone's own figures say only how many it has begun, so a folder of 328
// showed "0 / 2" (2026-10-21). Answered once; a source too big or too slow
// to count simply leaves rclone's figure in place.
void RunningJob::countSource() {
  const QStringList args = SourceCountArgs(mArgs);
  if (args.isEmpty()) {
    return;
  }
  mCounter = new QProcess(this);
  mCounter->setProcessChannelMode(QProcess::SeparateChannels);
  UseRclonePassword(mCounter);
  if (!mEnvironment.isEmpty()) {
    QProcessEnvironment environment = mCounter->processEnvironment();
    if (environment.isEmpty()) {
      environment = QProcessEnvironment::systemEnvironment();
    }
    for (auto it = mEnvironment.cbegin(); it != mEnvironment.cend(); ++it) {
      environment.insert(it.key(), it.value());
    }
    mCounter->setProcessEnvironment(environment);
  }
  QProcess *counter = mCounter;
  QObject::connect(counter,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   this, [this, counter](int status, QProcess::ExitStatus) {
                     counter->deleteLater();
                     if (mCounter == counter) {
                       mCounter = nullptr;
                     }
                     const QJsonObject said =
                         QJsonDocument::fromJson(counter->readAllStandardOutput()).object();
                     if (status != 0 || !said.contains(QLatin1String("count"))) {
                       return;
                     }
                     mSourceFiles = said.value(QLatin1String("count")).toVariant().toLongLong();
                     mStats.sourceFiles = mSourceFiles;
                     qCDebug(rbJob) << "the source has" << mSourceFiles << "files";
                     emit statsUpdated(mStats);
                   });
  QObject::connect(counter, &QProcess::errorOccurred, this, [this, counter](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      counter->deleteLater();
      if (mCounter == counter) {
        mCounter = nullptr;
      }
    }
  });
  counter->start(GetRclone(), args + GetRcloneConf(), QIODevice::ReadOnly);
}

void RunningJob::handleOutput() {
  while (mProcess->canReadLine()) {
    // The end of the line is removed and nothing else. This used to trim
    // both ends, which took the indentation off every line of "rclone tree"
    // -- and indentation is all that says which folder is inside which.
    QString line = QString::fromUtf8(mProcess->readLine());
    while (line.endsWith(QLatin1Char('\n')) || line.endsWith(QLatin1Char('\r'))) {
      line.chop(1);
    }

    // rclone announces the port it settled on. This is the only thing still
    // taken from the output; every figure comes from core/stats instead.
    //
    // A mount needs it too, and for more than figures: it is how the mount
    // script is reached and how unmounting asks rclone to quit. The mount
    // card used to carry its own regex for this line; there is one parser
    // now, in the core, tested against real output.
    if (mRcPort.isEmpty()) {
      if (const quint16 port = ParseRcServingPort(line)) {
        mRcPort = QString::number(port);
        if (mRc && !mRc->isRunning()) {
          mRc->start(port, mRcUser, mRcPass);
        }
        qCDebug(rbJob) << "remote control on port" << mRcPort;
        emit rcPortDiscovered(mRcPort);
        startMountScript();
      }
    }

    // The totals rclone states as it finishes. Kept apart from the figures
    // asked for while it ran and put in their place only at the end: a
    // report part way through a long transfer is older than the last answer
    // from core/stats, and must not be allowed to set the progress back.
    if (mKind == JobKind::Transfer && ApplyFinalTotalsLine(line, &mTotals)) {
      mHaveTotals = true;
    }

    // Our own polling would otherwise dominate the log at -vv and above.
    if (IsRcPollingNoise(line)) {
      continue;
    }

    // SECURITY: at -vv rclone echoes the remote-control password it read out
    // of the environment. Never let that reach a view, the clipboard, or a
    // log file (docs/ARCHITECTURE.md section 5).
    const QString safe = RedactOutputLine(line, mRcUser, mRcPass);
    mLog.appendLine(safe);
    emit outputLine(safe);
  }
}

void RunningJob::handleFinished(int exitCode) {
  if (mRc) {
    mRc->stop();
  }

  // Whatever rclone said last, before anything is concluded from it. Its
  // totals are the last lines it prints, and they can still be waiting to be
  // read when the news that it has exited arrives.
  if (mProcess != nullptr) {
    handleOutput();
  }

  // The script exists to serve the mount; when the mount is gone it has
  // nothing left to serve.
  if (mScriptProcess != nullptr &&
      mScriptProcess->state() != QProcess::NotRunning) {
    mScriptProcess->kill();
  }

  mExitCode = exitCode;
  mFinishedAt = QDateTime::currentDateTime();

  // Still counting when the transfer is over: the count is no longer wanted.
  if (mCounter != nullptr) {
    QProcess *counter = mCounter;
    mCounter = nullptr;
    counter->disconnect(this);
    counter->kill();
    counter->deleteLater();
  }

  // What rclone said it did, in place of what it had done by the last time
  // it was asked. Never smaller than what was already seen: a job that was
  // killed states no totals, and one that printed an early report and then
  // carried on has only stale ones.
  if (mHaveTotals) {
    mStats.bytes = qMax(mStats.bytes, mTotals.bytes);
    mStats.totalBytes = qMax(mStats.totalBytes, mTotals.totalBytes);
    mStats.transfers = qMax(mStats.transfers, mTotals.transfers);
    mStats.totalTransfers = qMax(mStats.totalTransfers, mTotals.totalTransfers);
    mStats.checks = qMax(mStats.checks, mTotals.checks);
    mStats.totalChecks = qMax(mStats.totalChecks, mTotals.totalChecks);
    mStats.errors = qMax(mStats.errors, mTotals.errors);
    mStats.valid = true;
  }

  // A job the user cancelled is not a job that failed, even though rclone
  // exits non-zero either way.
  if (mStopRequested) {
    mState = JobState::Stopped;
  } else {
    mState = exitCode == 0 ? JobState::Finished : JobState::Error;
  }

  mLog.finish(finalStatus());

  mProcess->deleteLater();
  mProcess = nullptr;

  emit finished(mState);
}

void RunningJob::startMountScript() {
  if (mKind != JobKind::Mount || mMountScript.isEmpty() ||
      mScriptProcess != nullptr || mRcPort.isEmpty()) {
    return;
  }

  // Only once the remote control is up: the script is given the port and the
  // login so it can talk to this mount, and there is nothing to give it
  // before rclone says which port it is on.
  mScriptProcess = new QProcess(this);
  // SECURITY: handed the remote-control login below and nothing else secret
  // -- not RCLONE_CONFIG_PASS, not the passwords a container is started with.
  mScriptProcess->setProcessEnvironment(UserProgramEnvironment());
  mScriptProcess->setProcessChannelMode(QProcess::MergedChannels);
  mScriptReport = ScriptReport();
  mScriptReport.started = true;
  mScriptReport.running = true;

  QObject::connect(mScriptProcess, &QProcess::readyRead, this, [this]() {
    while (mScriptProcess->canReadLine()) {
      const QString line = QString(mScriptProcess->readLine()).trimmed();
      // SECURITY: the script is handed the remote-control login as an
      // argument, and anything that echoes its arguments would print it back
      // (docs/ARCHITECTURE.md section 5).
      const QString safe = RedactOutputLine(line, mRcUser, mRcPass);
      mLog.appendLine(QStringLiteral("[script] ") + safe);
      mScriptReport.lines << safe;
      while (mScriptReport.lines.size() > kScriptLinesKept) {
        mScriptReport.lines.removeFirst();
      }
      emit scriptOutputLine(safe);
    }
  });

  QObject::connect(mScriptProcess, &QProcess::errorOccurred, this,
                   [this](QProcess::ProcessError error) {
                     const QString why = QString::fromLatin1(
                         QMetaEnum::fromType<QProcess::ProcessError>()
                             .valueToKey(error));
                     mScriptReport.error = why;
                     if (error == QProcess::FailedToStart) {
                       mScriptReport.running = false;
                     }
                     emit scriptFailed(why);
                   });

  QObject::connect(
      mScriptProcess,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [this](int exitCode, QProcess::ExitStatus) {
        mScriptReport.running = false;
        mScriptReport.exitCode = exitCode;
        emit scriptFinished(exitCode);
      });

  mScriptProcess->start(QDir::toNativeSeparators(mMountScript),
                        QStringList{GetRclone(), mRcPort, mRcUser, mRcPass,
                                    mDescription.dest},
                        QIODevice::ReadOnly);
}

void RunningJob::unmount() {
  // Unmounting is a request, not a kill: the mount stays up if a file on it
  // is open somewhere. Which is why this reports failure and the transfer
  // path has nothing like it.
  auto *client = new QProcess(this);
  client->setProcessChannelMode(QProcess::MergedChannels);

  QObject::connect(
      client,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [this, client](int status, QProcess::ExitStatus) {
        // Whatever the unmount had to say goes into the job's own output and
        // log. Without this an unmount that quietly failed left no trace at
        // all: the only evidence was a drive letter that would not go away.
        const QString reply = QString::fromUtf8(client->readAll()).trimmed();
        if (!reply.isEmpty()) {
          const QString safe = RedactOutputLine(reply, mRcUser, mRcPass);
          mLog.appendLine(QStringLiteral("[unmount] ") + safe);
          emit outputLine(QStringLiteral("[unmount] ") + safe);
        }

        const QString ending =
            QStringLiteral("[unmount] exit code %1").arg(status);
        mLog.appendLine(ending);
        emit outputLine(ending);

        client->deleteLater();
        if (status != 0 && isRunning()) {
          // Still mounted. Say so rather than leaving a card that claims to
          // be unmounting for ever.
          mStopRequested = false;
          emit stopFailed(QString::number(status));
        }
      });

  QObject::connect(client, &QProcess::errorOccurred, this,
                   [this, client](QProcess::ProcessError) {
                     const QString why =
                         QStringLiteral("[unmount] could not run: %1")
                             .arg(client->errorString());
                     mLog.appendLine(why);
                     emit outputLine(why);
                     if (isRunning()) {
                       mStopRequested = false;
                       emit stopFailed(client->errorString());
                     }
                   });

  // A mount with no remote control cannot be asked to quit on Windows, and
  // killing it leaves the drive letter behind. Better to say so than to look
  // like it worked.
#if defined(Q_OS_WIN32)
  if (mRcPort.isEmpty()) {
    const QString why = QStringLiteral(
        "[unmount] this mount has no remote control port, so it cannot be "
        "asked to quit -- unmount it from Windows instead");
    mLog.appendLine(why);
    emit outputLine(why);
    mStopRequested = false;
    emit stopFailed(QStringLiteral("no rc port"));
    return;
  }
#endif

#if defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD)
  client->start("umount", QStringList{mDescription.dest});
#elif defined(Q_OS_WIN32)
  // The login goes through the environment, same as the mount itself, so it
  // does not show up in the process list of this short-lived client.
  UseRcCredentials(client, mRcUser, mRcPass);
  client->start(GetRclone(),
                QStringList{"rc", "core/quit", "--rc-addr",
                            "localhost:" + mRcPort},
                QIODevice::ReadOnly);
#else
  client->start("fusermount", QStringList{"-u", mDescription.dest});
#endif
}

void RunningJob::setBandwidth(const QString &rate,
                              std::function<void(bool, const QString &)> done) {
  if (mRc == nullptr || !isRunning() || mRc->port() == 0) {
    done(false, QString());
    return;
  }
  QPointer<RunningJob> self(this);
  mRc->setBandwidth(rate, [self, done](bool ok, const QString &now) {
    if (self && ok) {
      self->mBandwidth = now;
      emit self->bandwidthChanged(now);
    }
    done(ok, now);
  });
}

void RunningJob::stop() {
  if (!isRunning() || mProcess == nullptr) {
    return;
  }

  mStopRequested = true;
  if (mRc) {
    mRc->stop();
  }

  if (mKind == JobKind::Mount) {
    unmount();
    return; // rclone exits on its own once the mount is released
  }

  mProcess->kill();
  mProcess->waitForFinished();
}
