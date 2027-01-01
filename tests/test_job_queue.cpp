#include "database.h"
#include "job_options.h"
#include "job_queue.h"
#include "job_registry.h"
#include "list_of_job_options.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

// The criterion for S3: a queue runs itself to the end with no widget
// anywhere. These tests link rbcore only, so if any of the rules for starting
// the next task had stayed in the window, none of this would build -- let
// alone pass.
class TestJobQueue : public QObject {
  Q_OBJECT

private:
  static QString appDir() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return QCoreApplication::applicationDirPath();
#else
    return QDir(QString::fromLocal8Bit(qgetenv("XDG_CONFIG_HOME")))
        .filePath("rclone-browser");
#endif
  }

  static QString iniPath() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return QDir(appDir()).filePath(
        QFileInfo(QCoreApplication::applicationFilePath()).baseName() + ".ini");
#else
    return QDir(appDir()).filePath("rclone-browser.ini");
#endif
  }

  static QString dbPath() {
    return QDir(appDir()).filePath(QStringLiteral("queue-test.db"));
  }

  // A task that copies one small file, which rclone finishes in well under a
  // second -- the queue is what is under test, not the transfer.
  JobOptions *makeCopyTask(const QString &name, const QString &dest) {
    auto *task = new JobOptions(false);
    task->description = name;
    task->operation = JobOptions::Copy;
    task->jobType = JobOptions::Upload;
    task->source = mSource->path();
    task->dest = dest;
    task->isFolder = true;
    task->uniqueId = QUuid::createUuid();
    ListOfJobOptions::getInstance()->Persist(task);
    return task;
  }

  // Runs the event loop until the queue has nothing left to do, or gives up.
  bool waitForQueue(int timeoutMs = 60000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
      if (JobQueue::instance().isEmpty() &&
          !JobQueue::instance().taskIsRunning()) {
        return true;
      }
      QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
      QThread::msleep(10);
    }
    return false;
  }

  std::unique_ptr<QTemporaryDir> mScratch;
  std::unique_ptr<QTemporaryDir> mSource;
  std::unique_ptr<QTemporaryDir> mDest;
  QString mRclone;

private slots:
  // Taken out before it ran -- one at a time, or everything waiting -- is
  // said, with which run it was. Running and finishing is not.
  void anEntryTakenOutIsSaidToBeTakenOut() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();
    queue.clear();
    QSignalSpy removed(&queue, &JobQueue::removed);

    const QString a = queue.enqueue(QStringLiteral("{task-a}"));
    const QString b = queue.enqueue(QStringLiteral("{task-b}"));
    const QString c = queue.enqueue(QStringLiteral("{task-c}"));

    queue.remove(b);
    QCOMPARE(removed.size(), 1);
    QCOMPARE(removed.at(0).at(0).toString(), b);

    queue.remove(QStringLiteral("{not-there}"));
    QCOMPARE(removed.size(), 1);

    queue.clear();
    QCOMPARE(removed.size(), 3);
    QStringList said{removed.at(1).at(0).toString(), removed.at(2).at(0).toString()};
    said.sort();
    QStringList expected{a, c};
    expected.sort();
    QCOMPARE(said, expected);
  }

  void initTestCase() {
    mRclone = QStandardPaths::findExecutable(QStringLiteral("rclone"));
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    mScratch.reset(new QTemporaryDir);
    QVERIFY(mScratch->isValid());
    qputenv("XDG_CONFIG_HOME", mScratch->path().toLocal8Bit());
    QVERIFY(QDir().mkpath(appDir()));
#endif
    QFile ini(iniPath());
    QVERIFY(ini.open(QIODevice::WriteOnly | QIODevice::Truncate));
    ini.close();
    QVERIFY2(IsPortableMode(), "portable mode did not take effect");

    Database::closeForThread();
    QFile::remove(dbPath());
    Database::setPath(dbPath());
    QVERIFY2(Database::connection().isOpen(),
             qPrintable(Database::lastError()));

    SetRclone(mRclone);
    SetRcloneConf(QString());

    // Nothing here competes with the queue, so it drives itself.
    JobQueue::instance().setDrivesItself(true);

    mSource.reset(new QTemporaryDir);
    mDest.reset(new QTemporaryDir);
    QVERIFY(mSource->isValid() && mDest->isValid());

    QFile payload(QDir(mSource->path()).filePath("hello.txt"));
    QVERIFY(payload.open(QIODevice::WriteOnly));
    payload.write("queued without a window\n");
    payload.close();
  }

  void cleanupTestCase() {
    const QString db = Database::path();
    Database::closeForThread();
    QFile::remove(db);
    QFile::remove(iniPath());
  }

  void cleanup() {
    JobQueue::instance().pause();
    JobQueue::instance().clear();
  }

  void enqueueAddsToTheBackAndGivesEachRunAnId() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    JobOptions *first = makeCopyTask("first", mDest->path());
    JobOptions *second = makeCopyTask("second", mDest->path());

    const QString a = queue.enqueue(first->uniqueId.toString());
    const QString b = queue.enqueue(second->uniqueId.toString());

    QCOMPARE(queue.count(), 2);
    QCOMPARE(queue.entries()[0].requestId, a);
    QCOMPARE(queue.entries()[1].requestId, b);

    // Two runs of the same task have to be tellable apart.
    QVERIFY(a != b);
    QVERIFY(!queue.taskIsRunning()); // paused: nothing may start
  }

  void aPausedQueueStartsNothing() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    JobOptions *task = makeCopyTask("paused", mDest->path());
    queue.enqueue(task->uniqueId.toString());

    QVERIFY(!queue.advance());
    QVERIFY(!queue.taskIsRunning());
    QCOMPARE(queue.count(), 1);
  }

  void movingReordersButNeverPastTheRunningEntry() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    JobOptions *a = makeCopyTask("a", mDest->path());
    JobOptions *b = makeCopyTask("b", mDest->path());
    JobOptions *c = makeCopyTask("c", mDest->path());
    queue.enqueue(a->uniqueId.toString());
    queue.enqueue(b->uniqueId.toString());
    const QString third = queue.enqueue(c->uniqueId.toString());

    QVERIFY(queue.move(2, 1));
    QCOMPARE(queue.entries()[1].requestId, third);

    QVERIFY(!queue.move(0, 5));  // outside the list
    QVERIFY(!queue.move(1, 1));  // nowhere to go
  }

  void clearingLeavesTheEntriesAlone_data() {
    QTest::addColumn<int>("count");
    QTest::newRow("three") << 3;
  }

  void clearingLeavesTheEntriesAlone() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QFETCH(int, count);
    for (int i = 0; i < count; ++i) {
      JobOptions *task = makeCopyTask(QStringLiteral("t%1").arg(i),
                                      mDest->path());
      queue.enqueue(task->uniqueId.toString());
    }
    QCOMPARE(queue.count(), count);

    queue.clear();
    QCOMPARE(queue.count(), 0);
  }

  void anEntryWhoseTaskIsGoneDoesNotStopTheQueue() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    JobOptions *doomed = makeCopyTask("deleted later", mDest->path());
    JobOptions *good = makeCopyTask("still here", mDest->path());

    queue.enqueue(doomed->uniqueId.toString());
    queue.enqueue(good->uniqueId.toString());

    ListOfJobOptions::getInstance()->Forget(doomed);

    queue.start();
    QVERIFY2(waitForQueue(), "the queue did not finish");

    // The dead entry went without a fight and the live one still ran.
    QVERIFY(QFile::exists(QDir(mDest->path()).filePath("hello.txt")));
  }

  // Step 0 of docs/QUEUE-MOVE.md: while the window still drives the queue,
  // this one must not. Two drivers would both start the head entry, and the
  // second start is a second rclone writing the same destination.
  void withTheSwitchOffTheQueueDoesNotMoveOnItsOwn() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();
    queue.setDrivesItself(false);

    QTemporaryDir first, second;
    QVERIFY(first.isValid() && second.isValid());
    const QString a =
        queue.enqueue(makeCopyTask("first", first.path())->uniqueId.toString());
    queue.enqueue(makeCopyTask("second", second.path())->uniqueId.toString());

    QSignalSpy started(&queue, &JobQueue::taskStarted);

    // Switching the queue on records that it is on. It must not start
    // anything: while the window drives, the window starts.
    queue.start();
    for (int i = 0; i < 20; ++i) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QThread::msleep(10);
    }
    QCOMPARE(started.count(), 0);
    QCOMPARE(queue.count(), 2);
    QVERIFY(queue.isRunning());
    QVERIFY(!QFile::exists(QDir(first.path()).filePath("hello.txt")));

    // Handing the wheel over is all it takes for it to carry on by itself.
    Q_UNUSED(a);
    queue.setDrivesItself(true);
    QVERIFY2(waitForQueue(), "the queue did not finish once it was driving");
    QVERIFY(QFile::exists(QDir(first.path()).filePath("hello.txt")));
    QVERIFY(QFile::exists(QDir(second.path()).filePath("hello.txt")));
  }

  // The measurement docs/QUEUE-MOVE.md asks for: while the window drives, it
  // starts the job itself and the queue only watches. Does the queue then
  // know that one of its entries is running? On screen it did not -- the tab
  // read ">>(0)" next to a row painted green -- and this is that situation
  // with the window taken out of it.
  void aJobStartedByTheWindowCountsAsTheQueuesOwn() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();
    queue.setDrivesItself(false);

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    JobOptions *task = makeCopyTask("started elsewhere", dest.path());
    const QString requestId = queue.enqueue(task->uniqueId.toString());

    QVERIFY(!queue.taskIsRunning()); // nothing has started it yet

    // Exactly what the window does: the same request id the queue holds.
    StartTask(task, QStringLiteral("queue"), requestId);

    QVERIFY2(queue.taskIsRunning(),
             "the queue does not know its own entry is running");
    QCOMPARE(queue.runningRequestId(), requestId);

    // And it must still know after the list is read again, which is what
    // every save does.
    queue.load();
    QVERIFY2(queue.taskIsRunning(), "reading the list lost track of it");

    // A paused queue holds on to its entry, so let it run to clear up.
    queue.setDrivesItself(true);
    queue.start();
    QVERIFY2(waitForQueue(), "the queue did not finish");
  }

  // Reported from the running application: pressing Stop and then stopping
  // the job took the entry out of the queue. A paused queue must keep what
  // it holds -- that is the difference between pausing and removing.
  void aPausedQueueKeepsTheEntryWhoseJobEnded() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();
    queue.setDrivesItself(true);

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    JobOptions *task = makeCopyTask("stopped mid-queue", dest.path());
    const QString requestId = queue.enqueue(task->uniqueId.toString());
    QCOMPARE(queue.count(), 1);

    StartTask(task, QStringLiteral("queue"), requestId);
    QVERIFY(queue.taskIsRunning());

    queue.pause(); // the user presses Stop while it runs
    queue.jobFinished(requestId);

    QCOMPARE(queue.count(), 1); // still queued, ready for the next Start
    QCOMPARE(queue.entries().first().requestId, requestId);
    QVERIFY(!queue.taskIsRunning());
  }

  // Reported from the running application: deleting a task took its row out
  // of the queue but the tab still counted it, because the entry only went
  // when something tried to start it.
  void deletingATaskTakesItsQueuedRunsWithIt() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    JobOptions *doomed = makeCopyTask("about to go", dest.path());
    JobOptions *kept = makeCopyTask("staying", dest.path());
    queue.enqueue(doomed->uniqueId.toString());
    const QString survives = queue.enqueue(kept->uniqueId.toString());
    QCOMPARE(queue.count(), 2);

    // Persist() and Forget() both announce the list has changed, which is
    // what the queue listens to.
    ListOfJobOptions::getInstance()->Forget(doomed);

    QCOMPARE(queue.count(), 1);
    QCOMPARE(queue.entries().first().requestId, survives);
  }

  // Reported from the running application: closing it with the queue going
  // and opening it again left the queue full and idle. Reading the entries
  // has to be followed by giving the head one its turn.
  void aQueueLeftRunningCarriesOnAfterARestart() {
    JobQueue &queue = JobQueue::instance();
    queue.setDrivesItself(true);

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    queue.pause();
    queue.enqueue(makeCopyTask("after restart", dest.path())->uniqueId
                      .toString());
    queue.start(); // recorded as running, and saved
    QVERIFY2(waitForQueue(), "the queue did not finish before the restart");

    // Queue something new, then read the list the way a restart does.
    queue.enqueue(
        makeCopyTask("second run", dest.path())->uniqueId.toString());
    queue.load();

    QVERIFY(queue.isRunning());
    QVERIFY2(waitForQueue(), "reading the queue back did not start it");
  }

  // The scheduler bug: enqueue() minted its own id, so a schedule held one
  // and the queue another, and everything that matches on it broke quietly.
  void aCallerCanNameTheRunItself() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    JobOptions *task = makeCopyTask("named by its caller", dest.path());

    const QString mine = QStringLiteral("{a-schedule-remembers-this}");
    const QString given = queue.enqueue(task->uniqueId.toString(), false, mine);

    QCOMPARE(given, mine);
    QCOMPARE(queue.entries().first().requestId, mine);

    // And it survives being written out and read back, or the schedule would
    // lose track of its run at the next restart.
    queue.load();
    QCOMPARE(queue.entries().first().requestId, mine);
  }

  // A job that is nothing to do with the queue must not disturb it. Two runs
  // of the same task are told apart by request id, which is the whole reason
  // there is one.
  void aJobThatIsNotOursLeavesTheQueueAlone() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    JobOptions *task = makeCopyTask("queued", dest.path());
    const QString ours = queue.enqueue(task->uniqueId.toString());
    QCOMPARE(queue.count(), 1);

    queue.jobFinished(QStringLiteral("{someone-elses-run}"));

    QCOMPARE(queue.count(), 1);
    QCOMPARE(queue.entries().first().requestId, ours);
  }

  // dryRun is per-entry and has to come back the same, or a dry run turns
  // into a real one at the next start.
  void aDryRunStaysADryRunAcrossARestart() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    queue.enqueue(makeCopyTask("real", dest.path())->uniqueId.toString(),
                  false);
    queue.enqueue(makeCopyTask("dry", dest.path())->uniqueId.toString(), true);

    queue.load();

    QCOMPARE(queue.count(), 2);
    QCOMPARE(queue.entries()[0].dryRun, false);
    QCOMPARE(queue.entries()[1].dryRun, true);
  }

  // The order is the queue. Anything that rewrites the list has to put it
  // back in the same order it was read.
  void theOrderSurvivesBeingWrittenAndReadBack() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir dest;
    QVERIFY(dest.isValid());
    QStringList expected;
    for (int i = 0; i < 5; ++i) {
      expected << queue.enqueue(
          makeCopyTask(QStringLiteral("t%1").arg(i), dest.path())
              ->uniqueId.toString());
    }

    QVERIFY(queue.move(4, 0));
    expected.move(4, 0);

    queue.load();

    QStringList back;
    for (const QueueEntry &entry : queue.entries()) {
      back << entry.requestId;
    }
    QCOMPARE(back, expected);
  }

  // One transfer at a time is what a queue means, and a job somebody started
  // by hand counts as that one.
  void nothingStartsWhileAnotherTransferIsGoing() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();
    queue.setDrivesItself(true);

    QTemporaryDir byHand, queued;
    QVERIFY(byHand.isValid() && queued.isValid());

    JobOptions *other = makeCopyTask("started by hand", byHand.path());
    JobOptions *waiting = makeCopyTask("waiting its turn", queued.path());
    queue.enqueue(waiting->uniqueId.toString());

    // Started outside the queue, with an id the queue knows nothing about.
    StartTask(other, QStringLiteral("task"),
              QUuid::createUuid().toString());
    QVERIFY(JobRegistry::instance().runningCount(JobKind::Transfer) > 0);

    QSignalSpy started(&queue, &JobQueue::taskStarted);
    queue.start();
    QCOMPARE(started.count(), 0); // the other one is in the way

    QVERIFY2(waitForQueue(), "the queue did not finish once the way was clear");
    QCOMPARE(started.count(), 1);
  }

  // The whole point of S3.
  void aQueueRunsItselfToTheEndWithNoWidget() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    QTemporaryDir first, second, third;
    QVERIFY(first.isValid() && second.isValid() && third.isValid());

    queue.enqueue(makeCopyTask("one", first.path())->uniqueId.toString());
    queue.enqueue(makeCopyTask("two", second.path())->uniqueId.toString());
    queue.enqueue(makeCopyTask("three", third.path())->uniqueId.toString());
    QCOMPARE(queue.count(), 3);

    QSignalSpy emptied(&queue, &JobQueue::emptied);
    QSignalSpy startedSpy(&queue, &JobQueue::taskStarted);

    queue.start();
    QVERIFY2(waitForQueue(), "the queue did not empty on its own");

    QCOMPARE(queue.count(), 0);
    QVERIFY(!queue.taskIsRunning());
    QCOMPARE(startedSpy.count(), 3);
    QCOMPARE(emptied.count(), 1);

    // Each one really copied, in its own destination.
    QVERIFY(QFile::exists(QDir(first.path()).filePath("hello.txt")));
    QVERIFY(QFile::exists(QDir(second.path()).filePath("hello.txt")));
    QVERIFY(QFile::exists(QDir(third.path()).filePath("hello.txt")));
  }

  // The queue survives a restart because it is stored, not because the window
  // remembered it.
  void theQueueIsReadBackAfterARestart() {
    JobQueue &queue = JobQueue::instance();
    queue.pause();

    JobOptions *task = makeCopyTask("kept", mDest->path());
    const QString requestId = queue.enqueue(task->uniqueId.toString());
    QCOMPARE(queue.count(), 1);

    // What a restart amounts to for the store.
    queue.load();

    QCOMPARE(queue.count(), 1);
    QCOMPARE(queue.entries().first().requestId, requestId);
    QCOMPARE(queue.entries().first().taskId, task->uniqueId.toString());
    QVERIFY(!queue.isRunning()); // it was paused, and that is remembered too
  }
};

QTEST_MAIN(TestJobQueue)
#include "test_job_queue.moc"
