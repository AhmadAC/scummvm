/* Crash and debug logging for phone builds.
 * Included by base/main.cpp BEFORE any ScummVM header (common/forbidden.h). */
#ifndef BASE_DEBUGLOG_H
#define BASE_DEBUGLOG_H

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <unwind.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace DebugLog {

static char path[1024];
static const int kSignals[] = { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP };
static const int kCount = sizeof(kSignals) / sizeof(kSignals[0]);
static struct sigaction previous[kCount];
static char altStack[65536];

static void put(int fd, const char *s) {
	ssize_t r = write(fd, s, strlen(s));
	(void)r;
}

static _Unwind_Reason_Code frame(struct _Unwind_Context *ctx, void *arg) {
	int fd = *(int *)arg;
	uintptr_t pc = _Unwind_GetIP(ctx);
	if (!pc)
		return _URC_NO_REASON;

	Dl_info info;
	char line[1024];
	if (dladdr((void *)pc, &info) && info.dli_fname) {
		snprintf(line, sizeof(line), "  pc %p  offset 0x%lx  %s  (%s)\n", (void *)pc,
		         (unsigned long)(pc - (uintptr_t)info.dli_fbase), info.dli_fname,
		         info.dli_sname ? info.dli_sname : "?");
	} else {
		snprintf(line, sizeof(line), "  pc %p\n", (void *)pc);
	}
	put(fd, line);
	return _URC_NO_REASON;
}

static void onCrash(int sig, siginfo_t *si, void *) {
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd >= 0) {
		char line[160];
		snprintf(line, sizeof(line), "\n=== NATIVE CRASH: signal %d, address %p, time %ld ===\n",
		         sig, si ? si->si_addr : 0, (long)time(0));
		put(fd, line);
		_Unwind_Backtrace(frame, &fd);
		put(fd, "=== END OF BACKTRACE ===\n");
		fsync(fd);
		close(fd);
	}
	/* Hand the signal back so the system still records the crash. */
	for (int i = 0; i < kCount; i++)
		if (kSignals[i] == sig)
			sigaction(sig, &previous[i], 0);
	raise(sig);
}

static void install() {
	const char *env = getenv("SCUMMVM_CRASHLOG"); /* set by DebugLogProvider on Android */
	if (env) {
		snprintf(path, sizeof(path), "%s", env);
	} else {
#if defined(__APPLE__) && TARGET_OS_IPHONE
		const char *home = getenv("HOME");
		if (!home)
			return;
		char old[1024];
		snprintf(path, sizeof(path), "%s/Documents/scummvm-debug.log", home);
		snprintf(old, sizeof(old), "%s/Documents/scummvm-debug-previous.log", home);
		rename(path, old); /* keep the log of the run that crashed */
		setenv("OS_ACTIVITY_DT_MODE", "YES", 1); /* ask NSLog to mirror to stderr */
		int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (fd >= 0) {
			dup2(fd, STDOUT_FILENO);
			dup2(fd, STDERR_FILENO);
			close(fd);
			setvbuf(stdout, 0, _IONBF, 0);
			put(STDERR_FILENO, "=== ScummVM debug log started ===\n");
		}
#else
		return;
#endif
	}

	stack_t ss;
	memset(&ss, 0, sizeof(ss));
	ss.ss_sp = altStack;
	ss.ss_size = sizeof(altStack);
	sigaltstack(&ss, 0);

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = onCrash;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (int i = 0; i < kCount; i++)
		sigaction(kSignals[i], &sa, &previous[i]);
}

} // End of namespace DebugLog

#endif
