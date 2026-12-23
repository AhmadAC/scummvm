package org.scummvm.scummvm;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import android.system.Os;
import android.util.Log;

import java.io.*;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Runs automatically at app start. Saves the previous run's log to
 * Download/ScummVM-logs and records the current run.
 */
public class DebugLogProvider extends ContentProvider {
	private static final String TAG = "ScummVMDebugLog";

	@Override
	public boolean onCreate() {
		try {
			Context ctx = getContext();
			final File session = new File(ctx.getFilesDir(), "session.log");
			final File crash = new File(ctx.getFilesDir(), "native-crash.log");

			if (session.exists() || crash.exists()) {
				export(ctx, session, crash);
			}
			session.delete();
			crash.delete();

			Os.setenv("SCUMMVM_CRASHLOG", crash.getAbsolutePath(), true);
			catchJavaCrashes(crash);
			recordLogcat(session);
		} catch (Exception e) {
			Log.e(TAG, "Could not start debug logging", e);
		}
		return true;
	}

	private void catchJavaCrashes(final File crash) {
		final Thread.UncaughtExceptionHandler old = Thread.getDefaultUncaughtExceptionHandler();
		Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
			try (PrintWriter w = new PrintWriter(new FileWriter(crash, true))) {
				w.println("=== JAVA CRASH on thread " + thread.getName() + " ===");
				error.printStackTrace(w);
			} catch (IOException ignored) {
			}
			if (old != null) {
				old.uncaughtException(thread, error);
			}
		});
	}

	private void recordLogcat(final File session) {
		Thread t = new Thread(() -> {
			try (OutputStream out = new FileOutputStream(session)) {
				Process p = new ProcessBuilder("logcat", "-v", "threadtime", "-T", "1")
						.redirectErrorStream(true).start();
				InputStream in = p.getInputStream();
				byte[] buf = new byte[4096];
				long total = 0;
				int n;
				while ((n = in.read(buf)) > 0 && total < 8 * 1024 * 1024) {
					out.write(buf, 0, n);
					out.flush();
					total += n;
				}
				p.destroy();
			} catch (IOException e) {
				Log.e(TAG, "logcat capture failed", e);
			}
		}, "debuglog");
		t.setDaemon(true);
		t.start();
	}

	private void export(Context ctx, File session, File crash) throws IOException {
		String name = "scummvm-debug-"
				+ new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date()) + ".log";

		if (Build.VERSION.SDK_INT >= 29) {
			ContentValues v = new ContentValues();
			v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
			v.put(MediaStore.MediaColumns.MIME_TYPE, "text/plain");
			v.put(MediaStore.MediaColumns.RELATIVE_PATH,
					Environment.DIRECTORY_DOWNLOADS + "/ScummVM-logs");
			Uri uri = ctx.getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
			if (uri == null) {
				throw new IOException("Could not create file in Downloads");
			}
			try (OutputStream out = ctx.getContentResolver().openOutputStream(uri)) {
				writeReport(ctx, out, session, crash);
			}
		} else {
			File dir = ctx.getExternalFilesDir(null);
			try (OutputStream out = new FileOutputStream(new File(dir, name))) {
				writeReport(ctx, out, session, crash);
			}
		}
	}

	private void writeReport(Context ctx, OutputStream out, File session, File crash)
			throws IOException {
		text(out, "Device: " + Build.MANUFACTURER + " " + Build.MODEL
				+ ", Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\n");

		text(out, "\n##### CRASH RECORD #####\n");
		copy(crash, out);

		if (Build.VERSION.SDK_INT >= 30) {
			text(out, "\n##### ANDROID EXIT REASON #####\n");
			ActivityManager am = (ActivityManager) ctx.getSystemService(Context.ACTIVITY_SERVICE);
			List<ApplicationExitInfo> exits =
					am.getHistoricalProcessExitReasons(ctx.getPackageName(), 0, 1);
			for (ApplicationExitInfo info : exits) {
				text(out, info.toString() + "\n");
			}
		}

		text(out, "\n##### LOG OF PREVIOUS RUN #####\n");
		copy(session, out);

		/* The system buffer may hold last lines the recorder missed. */
		text(out, "\n##### SYSTEM LOG TAIL #####\n");
		Process p = new ProcessBuilder("logcat", "-d", "-v", "threadtime", "-t", "1000")
				.redirectErrorStream(true).start();
		pipe(p.getInputStream(), out);
	}

	private static void text(OutputStream out, String s) throws IOException {
		out.write(s.getBytes("UTF-8"));
	}

	private static void copy(File f, OutputStream out) throws IOException {
		if (!f.exists()) {
			text(out, "(none)\n");
			return;
		}
		pipe(new FileInputStream(f), out);
	}

	private static void pipe(InputStream in, OutputStream out) throws IOException {
		try (InputStream src = in) {
			byte[] buf = new byte[8192];
			int n;
			while ((n = src.read(buf)) > 0) {
				out.write(buf, 0, n);
			}
		}
	}

	@Override
	public Cursor query(Uri u, String[] p, String s, String[] a, String o) { return null; }
	@Override
	public String getType(Uri u) { return null; }
	@Override
	public Uri insert(Uri u, ContentValues v) { return null; }
	@Override
	public int delete(Uri u, String s, String[] a) { return 0; }
	@Override
	public int update(Uri u, ContentValues v, String s, String[] a) { return 0; }
}
