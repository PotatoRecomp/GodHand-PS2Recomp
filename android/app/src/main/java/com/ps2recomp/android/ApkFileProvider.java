package com.ps2recomp.android;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;

/**
 * Zero-dependency read-only ContentProvider that exposes only the downloaded
 * update APK inside app cache (<cacheDir>/updates/update.apk) to Android's
 * PackageInstaller via FLAG_GRANT_READ_URI_PERMISSION.
 */
public final class ApkFileProvider extends ContentProvider {

    static final String AUTHORITY_SUFFIX = ".apkprovider";
    static final String MIME_APK = "application/vnd.android.package-archive";
    private static final String UPDATE_DIR = "updates";
    private static final String UPDATE_FILE = "update.apk";
    private static final String DISPLAY_NAME = "GodHand-update.apk";

    static File getUpdateDir(Context context) {
        return new File(context.getCacheDir(), UPDATE_DIR);
    }

    static File getUpdateApkFile(Context context) {
        return new File(getUpdateDir(context), UPDATE_FILE);
    }

    static Uri getUpdateApkUri(Context context) {
        return new Uri.Builder()
                .scheme("content")
                .authority(context.getPackageName() + AUTHORITY_SUFFIX)
                .appendPath(UPDATE_FILE)
                .build();
    }

    private File resolveWhitelistedFile(Uri uri) {
        Context ctx = getContext();
        if (ctx == null || uri == null) return null;
        String expectedAuth = ctx.getPackageName() + AUTHORITY_SUFFIX;
        if (!expectedAuth.equals(uri.getAuthority())) return null;
        if (!("/" + UPDATE_FILE).equals(uri.getPath())) return null;
        return getUpdateApkFile(ctx);
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public String getType(Uri uri) {
        return resolveWhitelistedFile(uri) != null ? MIME_APK : null;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        File file = resolveWhitelistedFile(uri);
        if (file == null || !file.isFile()) return null;

        String[] cols = (projection != null && projection.length > 0)
                ? projection
                : new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};

        String[] validCols = new String[cols.length];
        Object[] values = new Object[cols.length];
        int count = 0;
        for (String col : cols) {
            if (OpenableColumns.DISPLAY_NAME.equals(col)) {
                validCols[count] = OpenableColumns.DISPLAY_NAME;
                values[count] = DISPLAY_NAME;
                count++;
            } else if (OpenableColumns.SIZE.equals(col)) {
                validCols[count] = OpenableColumns.SIZE;
                values[count] = file.length();
                count++;
            }
        }
        String[] finalCols = new String[count];
        Object[] finalVals = new Object[count];
        System.arraycopy(validCols, 0, finalCols, 0, count);
        System.arraycopy(values, 0, finalVals, 0, count);

        MatrixCursor cursor = new MatrixCursor(finalCols, 1);
        cursor.addRow(finalVals);
        return cursor;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new SecurityException("ApkFileProvider is read-only");
        }
        File file = resolveWhitelistedFile(uri);
        if (file == null || !file.isFile()) {
            throw new FileNotFoundException("Update APK not available");
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException("ApkFileProvider is read-only");
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("ApkFileProvider is read-only");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("ApkFileProvider is read-only");
    }
}
