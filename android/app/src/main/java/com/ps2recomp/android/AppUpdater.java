package com.ps2recomp.android;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.provider.Settings;
import android.util.Log;
import android.view.View;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Checks GitHub Releases (public API, no token required) for manually published
 * tags, displays the release changelog, downloads the attached APK with a
 * progress overlay, and hands it off to Android's package installer.
 */
final class AppUpdater {

    private static final String TAG = "GH-Updater";
    private static final String PREFS_NAME = "gh_updater";
    private static final String PREF_LAST_AUTO_CHECK_MS = "last_auto_check_ms";
    private static final String PREF_CACHED_TAG = "cached_apk_tag";
    private static final String PREF_CACHED_SIZE = "cached_apk_size";

    private static final long STARTUP_DELAY_MS = 1800L;
    private static final long DIALOG_RETRY_DELAY_MS = 1500L;
    private static final int MAX_DIALOG_RETRIES = 20;
    private static final long STALE_APK_AGE_MS = 24L * 60L * 60L * 1000L;
    private static final int CONNECT_TIMEOUT_MS = 8000;
    private static final int READ_TIMEOUT_MS = 12000;
    private static final int MAX_REDIRECTS = 5;
    private static final int MAX_JSON_BYTES = 512 * 1024;
    private static final long MAX_APK_BYTES = 512L * 1024L * 1024L;
    private static final int MAX_CHANGELOG_CHARS = 6000;

    private static final AtomicBoolean checkInFlight = new AtomicBoolean(false);
    private static final AtomicBoolean downloadInFlight = new AtomicBoolean(false);
    private static final AtomicBoolean pendingInstallAfterPerm = new AtomicBoolean(false);
    private static volatile String dismissedTagThisSession = null;
    private static volatile ReleaseInfo pendingInstallRelease = null;
    private static volatile ReleaseInfo pendingStartupUpdate = null;
    private static volatile String pendingStartupCurrentTag = null;

    static final class ReleaseInfo {
        final String tagName;
        final String releaseName;
        final String body;
        final String htmlUrl;
        final String apkName;
        final String apkUrl;
        final long apkSize;

        ReleaseInfo(String tagName, String releaseName, String body, String htmlUrl,
                    String apkName, String apkUrl, long apkSize) {
            this.tagName = tagName;
            this.releaseName = releaseName;
            this.body = body;
            this.htmlUrl = htmlUrl;
            this.apkName = apkName;
            this.apkUrl = apkUrl;
            this.apkSize = apkSize;
        }
    }

    private AppUpdater() {}

    static String getCurrentTag(Context context) {
        String tag = getStringRes(context, "release_tag");
        return tag.isEmpty() ? "unknown" : tag;
    }

    private static String getUpdateRepo(Context context) {
        return getStringRes(context, "update_repo");
    }

    private static String getStringRes(Context context, String name) {
        if (context == null) return "";
        try {
            int id = context.getResources().getIdentifier(name, "string", context.getPackageName());
            if (id != 0) {
                String v = context.getString(id);
                return v != null ? v.trim() : "";
            }
        } catch (Throwable ignored) {}
        return "";
    }

    static void checkOnStartup(GameActivity activity) {
        if (activity == null) return;
        String repo = getUpdateRepo(activity);
        String currentTag = getCurrentTag(activity);
        if (repo.isEmpty() || "unknown".equals(currentTag)) return;

        cleanupStaleCachedApk(activity, currentTag);

        View decor = activity.getWindow() != null ? activity.getWindow().getDecorView() : null;
        if (decor == null) return;
        decor.postDelayed(() -> {
            if (activity.isFinishing() || activity.isDestroyed()) return;
            if (downloadInFlight.get()) return;
            runCheck(activity, repo, currentTag, false);
        }, STARTUP_DELAY_MS);
    }

    static void checkNow(GameActivity activity) {
        if (activity == null) return;
        if (downloadInFlight.get()) {
            UiDialog.showMessage(activity, "Update in Progress",
                    "An update download is already in progress.", true,
                    null, null, "OK", false, null);
            return;
        }
        String repo = getUpdateRepo(activity);
        String currentTag = getCurrentTag(activity);
        if (repo.isEmpty()) {
            UiDialog.showMessage(activity, "Check for Updates",
                    "Update repository is not configured in this build.", true,
                    null, null, "OK", false, null);
            return;
        }
        runCheck(activity, repo, currentTag, true);
    }

    static void onAppResume(GameActivity activity) {
        if (activity == null) return;
        if (pendingInstallAfterPerm.get() && activity.getPackageManager().canRequestPackageInstalls()) {
            pendingInstallAfterPerm.set(false);
            ReleaseInfo info = pendingInstallRelease;
            pendingInstallRelease = null;
            View decor = activity.getWindow() != null ? activity.getWindow().getDecorView() : null;
            Runnable launch = () -> {
                if (!activity.isFinishing() && !activity.isDestroyed()) {
                    launchInstallerIntent(activity, info);
                }
            };
            if (decor != null) decor.postDelayed(launch, 250L);
            else activity.runOnUiThread(launch);
            return;
        }
        tryShowPendingStartupUpdate(activity, 0);
    }

    private static void tryShowPendingStartupUpdate(GameActivity activity, int attempt) {
        ReleaseInfo info = pendingStartupUpdate;
        String curTag = pendingStartupCurrentTag;
        if (info == null || curTag == null) return;
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return;
        if (downloadInFlight.get() || info.tagName.equalsIgnoreCase(dismissedTagThisSession)) {
            pendingStartupUpdate = null;
            pendingStartupCurrentTag = null;
            return;
        }
        if (UiDialog.hasActive()) {
            if (attempt < MAX_DIALOG_RETRIES) {
                View decor = activity.getWindow() != null ? activity.getWindow().getDecorView() : null;
                if (decor != null) {
                    decor.postDelayed(() -> tryShowPendingStartupUpdate(activity, attempt + 1), DIALOG_RETRY_DELAY_MS);
                }
            }
            return;
        }
        pendingStartupUpdate = null;
        pendingStartupCurrentTag = null;
        showUpdateDialog(activity, curTag, info);
    }

    private static void runCheck(GameActivity activity, String repo, String currentTag, boolean interactive) {
        if (!checkInFlight.compareAndSet(false, true)) return;

        final AtomicBoolean cancelled = new AtomicBoolean(false);
        final UiDialog.Handle[] checkingDialog = new UiDialog.Handle[1];
        if (interactive) {
            checkingDialog[0] = UiDialog.showMessage(activity, "Checking for Updates",
                    "Contacting GitHub Releases...\n\nCurrent version: " + currentTag, true,
                    "Cancel", () -> cancelled.set(true),
                    null, false, null);
        }

        new Thread(() -> {
            try {
                FetchResult res = fetchLatestRelease(repo, currentTag);
                if (!interactive) {
                    activity.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                            .edit()
                            .putLong(PREF_LAST_AUTO_CHECK_MS, System.currentTimeMillis())
                            .apply();
                }

                activity.runOnUiThread(() -> {
                    if (checkingDialog[0] != null) checkingDialog[0].dismiss();
                    if (cancelled.get() || activity.isFinishing() || activity.isDestroyed()) return;

                    if (res.info == null) {
                        if (!interactive) return;
                        String releasesUrl = "https://github.com/" + repo + "/releases";
                        if (res.httpCode == 404) {
                            UiDialog.showMessage(activity, "No Releases Found",
                                    "No public GitHub releases have been published yet.\n\nCurrent version: " + currentTag,
                                    true,
                                    "Open GitHub", () -> activity.openUrl(releasesUrl),
                                    "OK", false, null);
                        } else {
                            String err = res.error != null ? res.error : ("HTTP " + res.httpCode);
                            UiDialog.showMessage(activity, "Update Check Failed",
                                    "Could not check GitHub Releases.\n\n" + err,
                                    true,
                                    "Open GitHub", () -> activity.openUrl(releasesUrl),
                                    "OK", false, null);
                        }
                        return;
                    }

                    ReleaseInfo info = res.info;
                    if (compareTags(info.tagName, currentTag) > 0) {
                        if (!interactive) {
                            if (info.tagName.equalsIgnoreCase(dismissedTagThisSession)) return;
                            if (UiDialog.hasActive()) {
                                pendingStartupUpdate = info;
                                pendingStartupCurrentTag = currentTag;
                                tryShowPendingStartupUpdate(activity, 0);
                                return;
                            }
                        }
                        showUpdateDialog(activity, currentTag, info);
                    } else if (interactive) {
                        UiDialog.showMessage(activity, "Up to Date",
                                "You already have the latest release.\n\n"
                                        + "Installed: " + currentTag + "\n"
                                        + "Latest on GitHub: " + info.tagName,
                                true,
                                null, null,
                                "OK", false, null);
                    }
                });
            } finally {
                checkInFlight.set(false);
            }
        }, "gh-update-check").start();
    }

    private static void showUpdateDialog(GameActivity activity, String currentTag, ReleaseInfo info) {
        StringBuilder sb = new StringBuilder();
        if (info.releaseName != null && !info.releaseName.isEmpty()
                && !info.releaseName.equalsIgnoreCase(info.tagName)) {
            sb.append(info.releaseName).append('\n');
        }
        sb.append("Current: ").append(currentTag).append("  ->  New: ").append(info.tagName);
        if (info.apkUrl != null && !info.apkUrl.isEmpty() && info.apkSize > 0) {
            sb.append("\nDownload size: ").append(formatBytes(info.apkSize));
        }
        sb.append("\n\nChangelog:\n").append(formatChangelog(info.body));

        String primaryLabel = (info.apkUrl != null && !info.apkUrl.isEmpty())
                ? "Update Now"
                : "Open Release";

        UiDialog.showMessage(activity,
                "Update Available (" + info.tagName + ")",
                sb.toString(),
                true,
                "Later", () -> dismissedTagThisSession = info.tagName,
                primaryLabel, false, () -> {
                    if (info.apkUrl != null && !info.apkUrl.isEmpty()) {
                        if (hasValidCachedApk(activity, info)) {
                            triggerApkInstall(activity, info);
                        } else {
                            startApkDownload(activity, info);
                        }
                    } else if (info.htmlUrl != null && !info.htmlUrl.isEmpty()) {
                        activity.openUrl(info.htmlUrl);
                    }
                });
    }

    private static void startApkDownload(GameActivity activity, ReleaseInfo info) {
        if (!downloadInFlight.compareAndSet(false, true)) return;

        final AtomicBoolean cancelled = new AtomicBoolean(false);
        final String displayName = (info.apkName != null && !info.apkName.isEmpty())
                ? info.apkName
                : (info.tagName + ".apk");
        final UiDialog.ProgressHandle progress = UiDialog.showProgress(
                activity,
                "Downloading " + info.tagName,
                "Connecting to GitHub...",
                "Cancel",
                () -> cancelled.set(true));

        new Thread(() -> {
            File dir = ApkFileProvider.getUpdateDir(activity);
            File dest = ApkFileProvider.getUpdateApkFile(activity);
            File part = new File(dir, "update.apk.part");
            String error = null;
            try {
                if (!dir.exists() && !dir.mkdirs()) {
                    throw new IOException("Failed to create cache directory");
                }
                if (part.exists()) part.delete();

                HttpURLConnection conn = openHttpsWithRedirects(
                        info.apkUrl, "application/octet-stream", getCurrentTag(activity));
                try {
                    int code = conn.getResponseCode();
                    if (code != HttpURLConnection.HTTP_OK) {
                        throw new IOException("Server returned HTTP " + code);
                    }
                    long expectedLen = conn.getContentLengthLong();
                    if (expectedLen <= 0 && info.apkSize > 0) {
                        expectedLen = info.apkSize;
                    }
                    if (expectedLen > MAX_APK_BYTES) {
                        throw new IOException("APK size exceeds limit");
                    }

                    long totalRead = 0L;
                    long lastUiMs = 0L;
                    byte[] header = new byte[4];
                    int headerRead = 0;

                    try (InputStream in = conn.getInputStream();
                         FileOutputStream out = new FileOutputStream(part)) {
                        byte[] buf = new byte[32768];
                        int r;
                        while ((r = in.read(buf)) > 0) {
                            if (cancelled.get()) {
                                return;
                            }
                            if (headerRead < 4) {
                                int copy = Math.min(4 - headerRead, r);
                                System.arraycopy(buf, 0, header, headerRead, copy);
                                headerRead += copy;
                            }
                            totalRead += r;
                            if (totalRead > MAX_APK_BYTES) {
                                throw new IOException("Download exceeded safety limit");
                            }
                            out.write(buf, 0, r);

                            long now = System.currentTimeMillis();
                            if (now - lastUiMs >= 120L) {
                                lastUiMs = now;
                                final long cur = totalRead;
                                final long exp = expectedLen;
                                activity.runOnUiThread(() -> {
                                    if (progress == null) return;
                                    if (exp > 0) {
                                        int pct = (int) Math.min(100L, (cur * 100L) / exp);
                                        progress.update(
                                                displayName + "\n" + formatBytes(cur) + " / " + formatBytes(exp)
                                                        + " (" + pct + "%)", pct);
                                    } else {
                                        progress.update(displayName + "\n" + formatBytes(cur), -1);
                                    }
                                });
                            }
                        }
                        out.flush();
                    }

                    if (cancelled.get()) return;
                    if (totalRead < 1024L || headerRead < 4
                            || header[0] != 0x50 || header[1] != 0x4B
                            || header[2] != 0x03 || header[3] != 0x04) {
                        throw new IOException("Downloaded file is not a valid APK");
                    }
                    if (expectedLen > 0 && totalRead != expectedLen) {
                        throw new IOException("Incomplete download (" + formatBytes(totalRead)
                                + " / " + formatBytes(expectedLen) + ")");
                    }

                    if (dest.exists() && !dest.delete()) {
                        throw new IOException("Failed to replace previous cached APK");
                    }
                    if (!part.renameTo(dest)) {
                        throw new IOException("Failed to finalize downloaded APK");
                    }

                    activity.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                            .edit()
                            .putString(PREF_CACHED_TAG, info.tagName)
                            .putLong(PREF_CACHED_SIZE, totalRead)
                            .apply();
                } finally {
                    conn.disconnect();
                }
            } catch (Throwable t) {
                Log.w(TAG, "APK download failed", t);
                error = t.getMessage() != null && !t.getMessage().isEmpty()
                        ? t.getMessage()
                        : t.getClass().getSimpleName();
            } finally {
                if (part.exists()) part.delete();
                downloadInFlight.set(false);
            }

            final String finalError = error;
            final boolean wasCancelled = cancelled.get();
            activity.runOnUiThread(() -> {
                if (progress != null) progress.dismiss();
                if (activity.isFinishing() || activity.isDestroyed()) return;
                if (wasCancelled) return;
                if (finalError != null) {
                    UiDialog.showMessage(activity, "Download Failed",
                            "Failed to download update (" + info.tagName + ").\n\n" + finalError,
                            true,
                            "Open in Browser", () -> {
                                if (info.htmlUrl != null && !info.htmlUrl.isEmpty()) {
                                    activity.openUrl(info.htmlUrl);
                                }
                            },
                            "Retry", false, () -> startApkDownload(activity, info));
                } else {
                    triggerApkInstall(activity, info);
                }
            });
        }, "gh-update-download").start();
    }

    private static void triggerApkInstall(GameActivity activity, ReleaseInfo info) {
        if (!activity.getPackageManager().canRequestPackageInstalls()) {
            pendingInstallAfterPerm.set(true);
            pendingInstallRelease = info;
            UiDialog.showMessage(activity, "Allow App Installs",
                    "Android requires permission for this app to install the downloaded update ("
                            + (info != null ? info.tagName : "APK") + ").\n\n"
                            + "Tap Open Settings, enable \"Allow from this source\", then press Back to continue installing.",
                    true,
                    "Cancel", () -> {
                        pendingInstallAfterPerm.set(false);
                        pendingInstallRelease = null;
                    },
                    "Open Settings", false, () -> {
                        try {
                            Intent i = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                    Uri.parse("package:" + activity.getPackageName()));
                            activity.startActivity(i);
                        } catch (Throwable t) {
                            pendingInstallAfterPerm.set(false);
                            pendingInstallRelease = null;
                            if (info != null && info.htmlUrl != null && !info.htmlUrl.isEmpty()) {
                                activity.openUrl(info.htmlUrl);
                            }
                        }
                    });
            return;
        }
        launchInstallerIntent(activity, info);
    }

    private static void launchInstallerIntent(GameActivity activity, ReleaseInfo info) {
        File apk = ApkFileProvider.getUpdateApkFile(activity);
        if (!apk.isFile() || apk.length() < 1024L) {
            UiDialog.showMessage(activity, "Installer Error",
                    "Downloaded APK is missing. Please try downloading again.",
                    true, null, null, "OK", false, null);
            return;
        }
        try {
            Uri uri = ApkFileProvider.getUpdateApkUri(activity);
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.setDataAndType(uri, ApkFileProvider.MIME_APK);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
            activity.startActivity(intent);
        } catch (Throwable t) {
            Log.w(TAG, "Failed to launch installer", t);
            UiDialog.showMessage(activity, "Installer Error",
                    "Could not open Android package installer.\n\n"
                            + (t.getMessage() != null ? t.getMessage() : t.getClass().getSimpleName()),
                    true,
                    "Open in Browser", () -> {
                        if (info != null && info.htmlUrl != null && !info.htmlUrl.isEmpty()) {
                            activity.openUrl(info.htmlUrl);
                        }
                    },
                    "OK", false, null);
        }
    }

    private static boolean hasValidCachedApk(Context context, ReleaseInfo info) {
        File apk = ApkFileProvider.getUpdateApkFile(context);
        if (!apk.isFile() || apk.length() < 1024L) return false;
        SharedPreferences prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        String cachedTag = prefs.getString(PREF_CACHED_TAG, "");
        long cachedSize = prefs.getLong(PREF_CACHED_SIZE, -1L);
        if (!info.tagName.equalsIgnoreCase(cachedTag)) return false;
        if (cachedSize > 0 && apk.length() != cachedSize) return false;
        if (info.apkSize > 0 && apk.length() != info.apkSize) return false;
        try (FileInputStream in = new FileInputStream(apk)) {
            byte[] magic = new byte[4];
            if (in.read(magic) != 4) return false;
            return magic[0] == 0x50 && magic[1] == 0x4B && magic[2] == 0x03 && magic[3] == 0x04;
        } catch (IOException ignored) {
            return false;
        }
    }

    private static void cleanupStaleCachedApk(Context context, String currentTag) {
        try {
            File dir = ApkFileProvider.getUpdateDir(context);
            File part = new File(dir, "update.apk.part");
            if (part.exists()) part.delete();

            File apk = ApkFileProvider.getUpdateApkFile(context);
            if (!apk.exists()) return;

            SharedPreferences prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            String cachedTag = prefs.getString(PREF_CACHED_TAG, "");
            boolean alreadyInstalled = !cachedTag.isEmpty() && compareTags(cachedTag, currentTag) <= 0;
            boolean tooOld = (System.currentTimeMillis() - apk.lastModified()) > STALE_APK_AGE_MS;
            if (alreadyInstalled || tooOld) {
                apk.delete();
                prefs.edit().remove(PREF_CACHED_TAG).remove(PREF_CACHED_SIZE).apply();
            }
        } catch (Throwable ignored) {}
    }

    private static final class FetchResult {
        final ReleaseInfo info;
        final int httpCode;
        final String error;

        FetchResult(ReleaseInfo info, int httpCode, String error) {
            this.info = info;
            this.httpCode = httpCode;
            this.error = error;
        }
    }

    private static FetchResult fetchLatestRelease(String repo, String currentTag) {
        String apiUrl = "https://api.github.com/repos/" + repo + "/releases/latest";
        HttpURLConnection conn = null;
        int apiCode = -1;
        String apiErr = null;
        try {
            conn = openHttpsWithRedirects(apiUrl, "application/vnd.github+json", currentTag);
            apiCode = conn.getResponseCode();
            if (apiCode == HttpURLConnection.HTTP_OK) {
                String json = readBoundedString(conn.getInputStream(), MAX_JSON_BYTES);
                ReleaseInfo info = parseReleaseJson(json);
                if (info != null) {
                    return new FetchResult(info, apiCode, null);
                }
                apiErr = "Release metadata was empty or invalid";
            } else if (apiCode == HttpURLConnection.HTTP_NOT_FOUND) {
                return new FetchResult(null, apiCode, "GitHub API returned HTTP 404");
            } else {
                apiErr = "GitHub API returned HTTP " + apiCode;
            }
        } catch (Throwable t) {
            Log.d(TAG, "GitHub API update check failed: " + t.getMessage());
            apiErr = t.getMessage() != null && !t.getMessage().isEmpty()
                    ? t.getMessage()
                    : t.getClass().getSimpleName();
        } finally {
            if (conn != null) conn.disconnect();
        }

        // Fallback to non-API github.com web endpoints (no 60 req/hr IP rate limit on CG-NAT/mobile networks).
        FetchResult web = fetchLatestReleaseWebFallback(repo, currentTag);
        if (web.info != null || web.httpCode == HttpURLConnection.HTTP_NOT_FOUND) {
            return web;
        }
        return new FetchResult(null, apiCode, apiErr != null ? apiErr : web.error);
    }

    private static FetchResult fetchLatestReleaseWebFallback(String repo, String currentTag) {
        HttpURLConnection conn = null;
        try {
            String latestUrl = "https://github.com/" + repo + "/releases/latest";
            conn = openHttpsWithRedirects(latestUrl, "text/html", currentTag);
            int code = conn.getResponseCode();
            String finalUrl = conn.getURL() != null ? conn.getURL().toString() : "";
            conn.disconnect();
            conn = null;
            if (code == HttpURLConnection.HTTP_NOT_FOUND) {
                return new FetchResult(null, code, "No public releases found");
            }
            if (code != HttpURLConnection.HTTP_OK) {
                return new FetchResult(null, code, "GitHub web returned HTTP " + code);
            }
            int tagMarker = finalUrl.indexOf("/releases/tag/");
            if (tagMarker < 0) {
                return new FetchResult(null, HttpURLConnection.HTTP_NOT_FOUND, "No public releases found");
            }
            String rawTag = finalUrl.substring(tagMarker + "/releases/tag/".length());
            int q = rawTag.indexOf('?');
            if (q >= 0) rawTag = rawTag.substring(0, q);
            int h = rawTag.indexOf('#');
            if (h >= 0) rawTag = rawTag.substring(0, h);
            String tag = URLDecoder.decode(rawTag, "UTF-8").trim();
            if (tag.isEmpty()) {
                return new FetchResult(null, code, "Could not parse release tag");
            }

            // 1) Fetch expanded_assets HTML fragment for exact APK asset URL.
            String bestApkName = "";
            String bestApkUrl = "";
            int bestScore = -1;
            try {
                String assetsUrl = "https://github.com/" + repo + "/releases/expanded_assets/" + rawTag;
                conn = openHttpsWithRedirects(assetsUrl, "text/html", currentTag);
                if (conn.getResponseCode() == HttpURLConnection.HTTP_OK) {
                    String html = readBoundedString(conn.getInputStream(), MAX_JSON_BYTES);
                    Pattern p = Pattern.compile("href=\"([^\"]+/releases/download/[^\"]+\\.apk)\"", Pattern.CASE_INSENSITIVE);
                    Matcher m = p.matcher(html);
                    while (m.find()) {
                        String href = m.group(1);
                        String fullUrl = href.startsWith("https://") ? href : ("https://github.com" + href);
                        int slash = fullUrl.lastIndexOf('/');
                        String aName = slash >= 0 ? URLDecoder.decode(fullUrl.substring(slash + 1), "UTF-8") : "update.apk";
                        String lower = aName.toLowerCase(Locale.US);
                        int score = 0;
                        if (lower.contains("arm64")) score += 2;
                        if (lower.contains("release")) score += 1;
                        if (score > bestScore) {
                            bestScore = score;
                            bestApkName = aName;
                            bestApkUrl = fullUrl;
                        }
                    }
                }
            } catch (Throwable ignored) {
            } finally {
                if (conn != null) {
                    conn.disconnect();
                    conn = null;
                }
            }

            // 2) Fetch releases.atom feed for release title and full changelog (no API rate limit).
            String releaseName = tag;
            String body = "";
            try {
                String atomUrl = "https://github.com/" + repo + "/releases.atom";
                conn = openHttpsWithRedirects(atomUrl, "application/atom+xml,text/xml,*/*", currentTag);
                if (conn.getResponseCode() == HttpURLConnection.HTTP_OK) {
                    String atom = readBoundedString(conn.getInputStream(), MAX_JSON_BYTES);
                    String needle = "/releases/tag/" + rawTag;
                    int pos = atom.indexOf(needle);
                    if (pos >= 0) {
                        int entryStart = atom.lastIndexOf("<entry>", pos);
                        int entryEnd = atom.indexOf("</entry>", pos);
                        if (entryStart >= 0 && entryEnd > entryStart) {
                            String entry = atom.substring(entryStart, entryEnd);
                            Matcher tm = Pattern.compile("<title[^>]*>(.*?)</title>", Pattern.DOTALL).matcher(entry);
                            if (tm.find()) {
                                String t = unescapeXml(tm.group(1)).trim();
                                if (!t.isEmpty()) releaseName = t;
                            }
                            Matcher cm = Pattern.compile("<content[^>]*>(.*?)</content>", Pattern.DOTALL).matcher(entry);
                            if (cm.find()) {
                                body = htmlToPlainText(unescapeXml(cm.group(1)));
                            }
                        }
                    }
                }
            } catch (Throwable ignored) {
            } finally {
                if (conn != null) {
                    conn.disconnect();
                    conn = null;
                }
            }

            return new FetchResult(new ReleaseInfo(tag, releaseName, body, finalUrl, bestApkName, bestApkUrl, 0L),
                    HttpURLConnection.HTTP_OK, null);
        } catch (Throwable t) {
            Log.d(TAG, "Web fallback update check failed: " + t.getMessage());
            String msg = t.getMessage() != null && !t.getMessage().isEmpty()
                    ? t.getMessage()
                    : t.getClass().getSimpleName();
            return new FetchResult(null, -1, msg);
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private static String unescapeXml(String s) {
        if (s == null || s.isEmpty()) return "";
        return s.replace("&lt;", "<")
                .replace("&gt;", ">")
                .replace("&quot;", "\"")
                .replace("&#39;", "'")
                .replace("&apos;", "'")
                .replace("&amp;", "&");
    }

    private static String htmlToPlainText(String html) {
        if (html == null || html.isEmpty()) return "";
        String s = html;
        s = s.replaceAll("(?i)<br\\s*/?>", "\n");
        s = s.replaceAll("(?i)<li[^>]*>", "\n- ");
        s = s.replaceAll("(?i)</(p|div|h[1-6]|ul|ol|li|tr)>", "\n");
        s = s.replaceAll("<[^>]+>", "");
        s = unescapeXml(s);
        s = s.replaceAll("[ \\t]+\\n", "\n").replaceAll("\\n{3,}", "\n\n").trim();
        return s;
    }

    private static HttpURLConnection openHttpsWithRedirects(String urlStr, String accept, String currentTag)
            throws IOException {
        String current = urlStr;
        for (int hop = 0; hop <= MAX_REDIRECTS; hop++) {
            URL url = new URL(current);
            if (!"https".equalsIgnoreCase(url.getProtocol())) {
                throw new IOException("Refusing non-HTTPS URL");
            }
            HttpURLConnection conn = (HttpURLConnection) url.openConnection();
            conn.setInstanceFollowRedirects(false);
            conn.setConnectTimeout(CONNECT_TIMEOUT_MS);
            conn.setReadTimeout(READ_TIMEOUT_MS);
            conn.setRequestMethod("GET");
            conn.setRequestProperty("Accept", accept);
            conn.setRequestProperty("User-Agent", "GodHand-PS2Recomp-Android/" + currentTag);
            int code = conn.getResponseCode();
            if (code == HttpURLConnection.HTTP_MOVED_PERM
                    || code == HttpURLConnection.HTTP_MOVED_TEMP
                    || code == HttpURLConnection.HTTP_SEE_OTHER
                    || code == 307 || code == 308) {
                String location = conn.getHeaderField("Location");
                conn.disconnect();
                if (location == null || location.isEmpty()) {
                    throw new IOException("Redirect without Location header");
                }
                current = new URL(url, location).toString();
                continue;
            }
            return conn;
        }
        throw new IOException("Too many redirects");
    }

    private static String readBoundedString(InputStream in, int maxBytes) throws IOException {
        try (InputStream stream = in; ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            int total = 0;
            int r;
            while ((r = stream.read(buf)) > 0) {
                total += r;
                if (total > maxBytes) {
                    throw new IOException("Response too large");
                }
                out.write(buf, 0, r);
            }
            return out.toString(StandardCharsets.UTF_8.name());
        }
    }

    static ReleaseInfo parseReleaseJson(String json) {
        if (json == null || json.trim().isEmpty()) return null;
        try {
            JSONObject obj = new JSONObject(json);
            if (obj.optBoolean("draft", false) || obj.optBoolean("prerelease", false)) {
                return null;
            }
            String tag = obj.optString("tag_name", "").trim();
            if (tag.isEmpty()) return null;
            String name = obj.optString("name", "").trim();
            String body = obj.optString("body", "");
            String htmlUrl = obj.optString("html_url", "").trim();
            if (!htmlUrl.startsWith("https://")) htmlUrl = "";

            String bestApkName = "";
            String bestApkUrl = "";
            long bestApkSize = 0L;
            int bestScore = -1;

            JSONArray assets = obj.optJSONArray("assets");
            if (assets != null) {
                for (int i = 0; i < assets.length(); i++) {
                    JSONObject asset = assets.optJSONObject(i);
                    if (asset == null) continue;
                    String aName = asset.optString("name", "").trim();
                    String aUrl = asset.optString("browser_download_url", "").trim();
                    long aSize = asset.optLong("size", 0L);
                    String lower = aName.toLowerCase(Locale.US);
                    if (!lower.endsWith(".apk") || !aUrl.startsWith("https://")) continue;

                    int score = 0;
                    if (lower.contains("arm64")) score += 2;
                    if (lower.contains("release")) score += 1;
                    if (score > bestScore) {
                        bestScore = score;
                        bestApkName = aName;
                        bestApkUrl = aUrl;
                        bestApkSize = aSize;
                    }
                }
            }

            return new ReleaseInfo(tag, name, body, htmlUrl, bestApkName, bestApkUrl, bestApkSize);
        } catch (Throwable ignored) {
            return null;
        }
    }

    /**
     * Compares release tags like v7 vs v6, v7.1 vs v7, v10 vs v9, v7 vs v7-beta1,
     * release-8 vs release-7. Returns >0 if latestTag is newer than currentTag.
     */
    static int compareTags(String latestTag, String currentTag) {
        if (latestTag == null || currentTag == null) return 0;
        String a = latestTag.trim();
        String b = currentTag.trim();
        if (a.isEmpty() || b.isEmpty()) return 0;
        if (a.equalsIgnoreCase(b)) return 0;

        ParsedTag pa = parseTag(a);
        ParsedTag pb = parseTag(b);
        if (pa.nums.isEmpty() || pb.nums.isEmpty()) {
            return a.equalsIgnoreCase(b) ? 0 : 1;
        }

        int maxLen = Math.max(pa.nums.size(), pb.nums.size());
        for (int i = 0; i < maxLen; i++) {
            long va = i < pa.nums.size() ? pa.nums.get(i) : 0L;
            long vb = i < pb.nums.size() ? pb.nums.get(i) : 0L;
            if (va != vb) return va > vb ? 1 : -1;
        }

        boolean aPre = !pa.suffix.isEmpty();
        boolean bPre = !pb.suffix.isEmpty();
        if (aPre != bPre) {
            return aPre ? -1 : 1;
        }
        if (!aPre) return 0;

        int cmp = compareSuffix(pa.suffix, pb.suffix);
        return Integer.compare(cmp, 0);
    }

    private static final class ParsedTag {
        final List<Long> nums;
        final String suffix;

        ParsedTag(List<Long> nums, String suffix) {
            this.nums = nums;
            this.suffix = suffix;
        }
    }

    private static ParsedTag parseTag(String tag) {
        int firstDigit = -1;
        for (int i = 0; i < tag.length(); i++) {
            char c = tag.charAt(i);
            if (c >= '0' && c <= '9') {
                firstDigit = i;
                break;
            }
        }
        if (firstDigit < 0) {
            return new ParsedTag(new ArrayList<>(), "");
        }
        String sub = tag.substring(firstDigit);
        int dash = sub.indexOf('-');
        int plus = sub.indexOf('+');
        int sep = -1;
        if (dash >= 0 && plus >= 0) sep = Math.min(dash, plus);
        else if (dash >= 0) sep = dash;
        else if (plus >= 0) sep = plus;

        String core = sep >= 0 ? sub.substring(0, sep) : sub;
        String suffix = (sep >= 0 && sub.charAt(sep) == '-')
                ? sub.substring(sep + 1).trim().toLowerCase(Locale.US)
                : "";
        return new ParsedTag(extractNumbers(core), suffix);
    }

    private static List<Long> extractNumbers(String s) {
        List<Long> out = new ArrayList<>();
        long cur = 0L;
        boolean inNum = false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c >= '0' && c <= '9') {
                inNum = true;
                if (cur < 1_000_000_000_000L) {
                    cur = cur * 10L + (c - '0');
                }
            } else if (inNum) {
                out.add(cur);
                cur = 0L;
                inNum = false;
            }
        }
        if (inNum) out.add(cur);
        return out;
    }

    private static int compareSuffix(String a, String b) {
        String alphaA = a.replaceAll("[0-9._-]+", "");
        String alphaB = b.replaceAll("[0-9._-]+", "");
        int alphaCmp = alphaA.compareToIgnoreCase(alphaB);
        if (alphaCmp != 0) return alphaCmp;

        List<Long> na = extractNumbers(a);
        List<Long> nb = extractNumbers(b);
        int maxLen = Math.max(na.size(), nb.size());
        for (int i = 0; i < maxLen; i++) {
            long va = i < na.size() ? na.get(i) : 0L;
            long vb = i < nb.size() ? nb.get(i) : 0L;
            if (va != vb) return va > vb ? 1 : -1;
        }
        return a.compareToIgnoreCase(b);
    }

    static String formatChangelog(String body) {
        if (body == null) return "No changelog provided.";
        String cleaned = body.replace("\r\n", "\n").replace('\r', '\n').trim();
        if (cleaned.isEmpty()) return "No changelog provided.";

        StringBuilder out = new StringBuilder();
        String[] lines = cleaned.split("\n", -1);
        for (int i = 0; i < lines.length; i++) {
            String line = lines[i];
            String trimmed = line.trim();
            if (trimmed.startsWith("#")) {
                int j = 0;
                while (j < trimmed.length() && trimmed.charAt(j) == '#') j++;
                line = trimmed.substring(j).trim();
            }
            line = line.replace("**", "");
            if (i > 0) out.append('\n');
            out.append(line);
            if (out.length() >= MAX_CHANGELOG_CHARS) {
                out.setLength(MAX_CHANGELOG_CHARS);
                out.append("\n...");
                break;
            }
        }
        return out.toString();
    }

    static String formatBytes(long bytes) {
        if (bytes < 0) return "?";
        if (bytes < 1024L) return bytes + " B";
        if (bytes < 1024L * 1024L) {
            return String.format(Locale.US, "%.1f KB", bytes / 1024.0);
        }
        return String.format(Locale.US, "%.2f MB", bytes / (1024.0 * 1024.0));
    }
}
