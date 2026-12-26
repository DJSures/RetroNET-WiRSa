#include "jobs.h"
#include "catalogue.h"
#include "settings.h"
#include "text.h"
#include "web.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#define KEPT_JOBS 16              /* In memory. The others are only on the card. */

struct Work {

  JobInfo  info;
  String   address;
  uint32_t order = 0;
};

static Work              g_work[KEPT_JOBS];
static uint32_t          g_order;
static SemaphoreHandle_t g_gate;
static TaskHandle_t      g_worker;

struct Gate {

  Gate() { xSemaphoreTake(g_gate, portMAX_DELAY); }
  ~Gate() { xSemaphoreGive(g_gate); }
};

String jobFolder(uint32_t id) {

  return String(ROOT "/JOBS/") + String(id, HEX);
}

/* ---------------------------------------------------------------- what is on the card */

/* JOB.TXT appears when everything is done: item, size, files, title, name, message */
static bool loadJob(uint32_t id, JobInfo &job) {

  LineFile file;
  String line, path = jobFolder(id) + "/JOB.TXT";

  if (!file.open(path) || !file.next(line))
    return false;

  job.id = id;
  job.item = strtoul(fieldAt(line, 0).c_str(), NULL, 10);
  job.size = strtoul(fieldAt(line, 1).c_str(), NULL, 10);
  job.files = fieldAt(line, 2).toInt();
  job.title = fieldAt(line, 3);
  job.name = fieldAt(line, 4);
  job.message = fieldAt(line, 5);
  job.state = JOB_READY;
  job.percent = 100;

  return true;
}

static bool storeJob(const JobInfo &job) {

  DiskFile file;
  String line = String(job.item) + "\t" + job.size + "\t" + job.files + "\t" + clean(job.title) + "\t" + clean(job.name) + "\t" + clean(job.message) + "\n";

  return file.open(jobFolder(job.id) + "/JOB.TXT", O_WRONLY | O_CREAT | O_TRUNC) && file.write(line.c_str(), line.length());
}

/* The date of JOB.TXT says when a download was last used */
static void touchJob(uint32_t id) {

  utime((jobFolder(id) + "/JOB.TXT").c_str(), NULL);
}

/* The time a job was used, for every folder under JOBS */
static void walkJobs(const std::function<void(uint32_t id, time_t used)> &found) {

  DIR *list = opendir(ROOT "/JOBS");
  struct dirent *entry;
  std::vector<uint32_t> ids;

  if (list == NULL)
    return;

  while ((entry = readdir(list)) != NULL)
    ids.push_back(strtoul(entry->d_name, NULL, 16));

  closedir(list);

  for (uint32_t id : ids) {

    struct stat info;

    found(id, stat((jobFolder(id) + "/JOB.TXT").c_str(), &info) == 0 ? info.st_mtime : 0);
  }
}

static Work *findWork(uint32_t id) {

  for (Work &work : g_work) {

    if (work.info.state != JOB_NONE && work.info.id == id)
      return &work;
  }

  return NULL;
}

/* Deletes what nobody has used for the longest time, until there is room. Never what is wanted right now. */
static bool makeRoom(uint32_t megabytes, uint32_t keep) {

  while (freeMegabytes() < megabytes) {

    uint32_t oldest = 0;
    time_t since = 0;

    walkJobs([&](uint32_t id, time_t used) {

      if (id != keep && id != 0 && (oldest == 0 || used < since)) {

        oldest = id;
        since = used;
      }
    });

    if (oldest == 0)
      return false;

    {
      Gate gate;
      Work *work = findWork(oldest);

      if (work != NULL)
        *work = Work();
    }

    deleteTree(jobFolder(oldest));

    /* Something that cannot be deleted must not keep us here */
    if (fileExists(jobFolder(oldest) + "/JOB.TXT"))
      return false;
  }

  return true;
}

/* ---------------------------------------------------------------- files of a download */

bool findEntry(const String &folder, const String &original, int number, Entry &entry) {

  LineFile file;
  DiskFile index;
  String line;
  uint32_t place = 0;

  entry = Entry();
  entry.number = number;

  if (number == 0) {

    entry.path = original;
    entry.dos = dosName(original);

    return true;
  }

  if (number < 0 || !index.open(folder + "/FILES.IDX", O_RDONLY) || !index.seek((number - 1) * 4) || index.read(&place, 4) != 4)
    return false;

  index.close();

  if (!file.open(folder + "/FILES.TXT", place) || !file.next(line) || fieldAt(line, 0).toInt() != number)
    return false;

  entry.size = strtoul(fieldAt(line, 1).c_str(), NULL, 10);
  entry.kind = fieldAt(line, 2)[0];
  entry.offset = strtoul(fieldAt(line, 3).c_str(), NULL, 10);
  entry.dos = fieldAt(line, 4);
  entry.path = fieldAt(line, 5);

  return true;
}

Range rangeOf(const String &folder, const Range &original, const Entry &entry) {

  Range range;

  if (entry.number == 0)
    return original;

  range.path = folder + "/FILES.BIN";
  range.start = entry.offset;
  range.length = entry.size;

  return range;
}

bool findJobFile(uint32_t id, int number, Entry &entry, Range &range) {

  JobInfo job;
  Range original;
  String folder = jobFolder(id);

  if (!getJob(id, job) || job.state != JOB_READY || !findEntry(folder, job.name, number, entry))
    return false;

  original.path = folder + "/ORIGINAL.BIN";
  original.length = job.size;

  if (number == 0)
    entry.size = job.size;

  range = rangeOf(folder, original, entry);

  return true;
}

/* ---------------------------------------------------------------- the worker */

static void report(uint32_t id, JobState state, int percent, const String &message) {

  Gate gate;
  Work *work = findWork(id);

  if (work == NULL)
    return;

  work->info.state = state;
  work->info.percent = percent;
  work->info.message = message;
}

/* Fetches the file. A broken connection continues where it was. */
static bool download(const Work &work, uint32_t &size, String &error) {

  String path = jobFolder(work.info.id) + "/ORIGINAL.BIN";
  uint32_t limit = g_settings.largest * 1048576UL, done = 0;
  uint8_t *buffer = (uint8_t *)malloc(4096);
  DiskFile file;
  bool isDone = false;

  if (buffer == NULL || !file.open(path, O_RDWR | O_CREAT | O_TRUNC)) {

    free(buffer);
    error = "The SD card cannot be written.";

    return false;
  }

  for (int attempt = 0; attempt < 4 && !isDone; attempt++) {

    WebReader reader;
    int filled = 0, got = 0;
    int64_t total;

    if (attempt > 0)
      delay(3000 * attempt);

    if (!reader.open(work.address, done, true, error)) {

      if (reader.isFinal)
        break;

      continue;
    }

    /* A host that cannot continue starts again */
    done = reader.start;
    total = reader.length < 0 ? -1 : done + reader.length;

    if (total > limit) {

      error = "The file is larger than the " + String(g_settings.largest) + " MB this server accepts.";
      break;
    }

    if (!file.seek(done) || !makeRoom(total < 0 ? 100 : total / 1048576 + 3, work.info.id)) {

      error = "The SD card is full.";
      break;
    }

    error = "";

    /* Whole sectors make the card several times faster */
    while (error.length() == 0 && (got = reader.read(buffer + filled, 4096 - filled)) >= 0) {

      filled += got;

      if (filled < 4096 && got > 0)
        continue;

      if (filled > 0 && !file.write(buffer, filled))
        error = "The SD card is full.";

      done += filled;
      filled = 0;

      if (done > limit)
        error = "The file is larger than the " + String(g_settings.largest) + " MB this server accepts.";

      if (got == 0)
        break;

      report(work.info.id, JOB_BUSY, total > 0 ? done * 90ULL / total : 0, "Fetching, " + (done < 1024 ? String("0 KB") : sizeText(done)));
    }

    if (error.length() > 0)
      break;

    if (got == 0) {

      isDone = true;
    } else {

      /* What has arrived so far is kept */
      if (filled > 0 && file.write(buffer, filled))
        done += filled;

      error = "The connection to the repository broke several times.";
    }
  }

  free(buffer);
  size = done;

  if (isDone && done == 0) {

    error = "The repository sent an empty file.";
    return false;
  }

  return isDone;
}

static void doWork(const Work &work) {

  uint32_t id = work.info.id;
  String folder = jobFolder(id), error, reason;
  JobInfo done = work.info;
  int damaged = 0;
  Range original;

  report(id, JOB_BUSY, 0, "Calling the repository");
  deleteTree(folder);
  makeFolder(folder);

  if (!download(work, done.size, error)) {

    deleteTree(folder);
    report(id, JOB_FAILED, 0, error);

    return;
  }

  original.path = folder + "/ORIGINAL.BIN";
  original.length = done.size;

  /* Card space for the content was not known before */
  makeRoom(done.size / 1048576 * 4 + 5, id);

  if (kindOf(original) == 'A') {

    report(id, JOB_BUSY, 90, "Unpacking");

    if (unpackArchive(original, folder, done.files, damaged, [&](int percent) { report(id, JOB_BUSY, 90 + percent / 10, "Unpacking"); }, reason)) {

      done.message = String(done.files) + (done.files == 1 ? " file ready" : " files ready");

      if (damaged > 0)
        done.message += ", " + String(damaged) + " damaged and left out";
    } else {

      done.files = 0;
      done.message = "Ready as it is. " + reason;
      unlink((folder + "/FILES.BIN").c_str());
    }
  } else {

    done.message = "Ready as it is";
  }

  done.state = JOB_READY;
  done.percent = 100;

  if (!storeJob(done)) {

    deleteTree(folder);
    report(id, JOB_FAILED, 0, "The SD card is full.");

    return;
  }

  Gate gate;
  Work *kept = findWork(id);

  if (kept != NULL)
    kept->info = done;
}

static void workerTask(void *) {

  while (true) {

    Work next;

    {
      Gate gate;

      for (Work &work : g_work) {

        if (work.info.state == JOB_WAITING && (next.info.state == JOB_NONE || work.order < next.order))
          next = work;
      }
    }

    if (next.info.state == JOB_NONE)
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
    else
      doWork(next);
  }
}

void startWorker() {

  g_gate = xSemaphoreCreateMutex();
  xTaskCreate(workerTask, "worker", 8192, NULL, 1, &g_worker);
}

/* ---------------------------------------------------------------- for callers */

uint32_t enqueueJob(uint32_t item, int source, String &error) {

  Work work;
  JobInfo kept;

  if (!findSource(item, source, work.info.title, work.info.name, work.address, error))
    return 0;

  /* The games site makes a new address each time, so the number comes from the title */
  String mark = String(item) + "/" + source;
  uint32_t id = (checksum(mark.c_str(), mark.length()) & 0x3FFFFFFF) | 1;

  work.info.id = id;
  work.info.item = item;
  work.info.name = leafOf(work.info.name);

  if (loadJob(id, kept)) {

    touchJob(id);
    return id;
  }

  Gate gate;
  Work *place = findWork(id);

  if (place != NULL && place->info.state != JOB_FAILED && place->info.state != JOB_READY)
    return id;

  /* A place of its own, or that of the oldest one that has finished */
  for (Work &other : g_work) {

    if (place != NULL && (place->info.id == id || place->info.state == JOB_NONE))
      break;

    if (other.info.state == JOB_WAITING || other.info.state == JOB_BUSY)
      continue;

    if (place == NULL || other.info.state == JOB_NONE || other.order < place->order)
      place = &other;
  }

  if (place == NULL) {

    error = "Too many downloads are waiting already.";
    return 0;
  }

  work.info.state = JOB_WAITING;
  work.info.message = "Waiting";
  work.order = ++g_order;
  *place = work;
  xTaskNotifyGive(g_worker);

  return id;
}

bool getJob(uint32_t id, JobInfo &job) {

  {
    Gate gate;
    Work *work = findWork(id);

    if (work != NULL) {

      job = work->info;
      return true;
    }
  }

  return loadJob(id, job);
}

void listJobs(const std::function<bool(const JobInfo &)> &found) {

  std::vector<std::pair<time_t, uint32_t>> jobs;

  walkJobs([&](uint32_t id, time_t used) {

    if (used != 0)
      jobs.push_back({ used, id });
  });

  std::sort(jobs.rbegin(), jobs.rend());

  for (auto &one : jobs) {

    JobInfo job;

    if (loadJob(one.second, job) && !found(job))
      return;
  }
}

JobInfo currentJob() {

  Gate gate;

  for (Work &work : g_work) {

    if (work.info.state == JOB_BUSY)
      return work.info;
  }

  return JobInfo();
}
