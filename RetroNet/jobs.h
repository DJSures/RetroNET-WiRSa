#pragma once
#include "archive.h"

/*
 * Downloads. Each has a folder of its own under JOBS, with the original and what was in it. Its number follows from the
 * address of the file, so a second caller who wants the same finds it there.
 */
enum JobState { JOB_NONE, JOB_WAITING, JOB_BUSY, JOB_READY, JOB_FAILED };

struct JobInfo {

  uint32_t id = 0, item = 0, size = 0;
  JobState state = JOB_NONE;
  int      percent = 0, files = 0;                  /* Files that came out of the archive */
  String   title, name, message;
};

void startWorker();

/* Returns the number of the job, or 0 */
uint32_t enqueueJob(uint32_t item, int source, String &error);
bool     getJob(uint32_t id, JobInfo &job);

/* The newest first. The callback returns false to stop. */
void     listJobs(const std::function<bool(const JobInfo &)> &job);

String   jobFolder(uint32_t id);

/* Number 0 is the original. False when there is no such file. */
bool     findEntry(const String &folder, const String &original, int number, Entry &entry);
Range    rangeOf(const String &folder, const Range &original, const Entry &entry);
bool     findJobFile(uint32_t id, int number, Entry &entry, Range &range);

/* What the display shows: the download that is running, or an empty title */
JobInfo  currentJob();
