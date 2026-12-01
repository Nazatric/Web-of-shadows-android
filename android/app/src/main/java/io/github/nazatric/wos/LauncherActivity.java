package io.github.nazatric.wos;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.io.FileInputStream;
import java.io.InputStream;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * What the app opens on: pick your own ISO once, then play.
 *
 * <p>The first launch shows one button. It opens Android's file picker; the chosen Xbox 360 disc
 * image is read where it lies (Downloads, an SD card, a USB drive - nothing is uploaded and the
 * file is not modified), its files are extracted into the app's private storage, and the button
 * becomes Play. Every launch after that starts the game at once. The extracted game is the app's
 * own, so uninstalling removes it and the ISO can be deleted once setup is done.
 *
 * <p>The game's code is compiled into the APK, so the executable on the disc is checked against the
 * one this build was made from when the build recorded it (an asset the CI writes when it has the
 * game): a disc of another version would not match the code that runs it.
 */
public class LauncherActivity extends Activity {
    private static final int REQUEST_ISO = 1;
    /** The folder the extracted game lives in, inside the app's private storage. */
    static final String GAME_FOLDER = "game";
    /** Where an extraction lands first, so an interrupted one never looks like a game. */
    static final String STAGING_FOLDER = "game-partial";
    /** The folder players copied the game to before the ISO flow existed. */
    private static final String LEGACY_FOLDER = "WoS";
    /** The CI writes the executable's SHA-256 here when it builds with the game. */
    private static final String EXPECTED_HASH_ASSET = "wos-expected-xex.sha256";

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private TextView statusView;
    private ProgressBar progressBar;
    private Button primaryButton;
    private Button secondaryButton;
    private boolean busy;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        buildInterface();
        refresh();
    }

    @Override
    protected void onDestroy() {
        worker.shutdown();
        super.onDestroy();
    }

    // --- the folders ---

    private File privateGame() {
        return new File(getFilesDir(), GAME_FOLDER);
    }

    private File staging() {
        return new File(getFilesDir(), STAGING_FOLDER);
    }

    @SuppressWarnings("deprecation")
    private File legacyGame() {
        return new File(Environment.getExternalStorageDirectory(), LEGACY_FOLDER);
    }

    /** The folder the game runs from, or null until one holds an executable. */
    private File installedGame() {
        if (hasExecutable(privateGame())) {
            return privateGame();
        }
        if (hasExecutable(legacyGame())) {
            return legacyGame();
        }
        return null;
    }

    private static boolean hasExecutable(File folder) {
        return new File(folder, XboxIsoExtractor.REQUIRED_FILE).isFile();
    }

    /** Whether this APK carries the game's compiled code (a build made with the game's executable). */
    private boolean hasTitleCode() {
        return new File(getApplicationInfo().nativeLibraryDir, "libmain.so").isFile();
    }

    // --- the interface ---

    private void buildInterface() {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        int padding = (int) (32 * getResources().getDisplayMetrics().density);
        layout.setPadding(padding, padding, padding, padding);

        TextView title = new TextView(this);
        title.setText(R.string.launcher_title);
        title.setTextSize(24);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        statusView = new TextView(this);
        statusView.setTextSize(15);
        statusView.setGravity(Gravity.CENTER);
        statusView.setPadding(0, padding, 0, padding / 2);
        layout.addView(statusView);

        progressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setIndeterminate(false);
        progressBar.setMax(1000);
        LinearLayout.LayoutParams progressParams =
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                              LinearLayout.LayoutParams.WRAP_CONTENT);
        layout.addView(progressBar, progressParams);

        primaryButton = new Button(this);
        primaryButton.setOnClickListener(view -> onPrimary());
        layout.addView(primaryButton, buttonParams());

        secondaryButton = new Button(this);
        secondaryButton.setOnClickListener(view -> pickIso());
        layout.addView(secondaryButton, buttonParams());

        setContentView(layout);
    }

    private LinearLayout.LayoutParams buttonParams() {
        return new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                             LinearLayout.LayoutParams.WRAP_CONTENT);
    }

    private void setText(TextView view, String text) {
        view.setText(text);
    }

    private void setButton(Button button, int label, boolean enabled) {
        button.setText(label);
        button.setEnabled(enabled);
    }

    /** Shows what the player can do now: choose an ISO, or play. */
    private void refresh() {
        File game = installedGame();
        boolean titleCode = hasTitleCode();
        boolean installed = game != null;
        if (busy) {
            return;
        }
        progressBar.setVisibility(View.GONE);  // shown while an image is being extracted
        if (installed) {
            String where = getString(R.string.launcher_ready, game.getAbsolutePath());
            if (!titleCode) {
                where += "\n\n" + getString(R.string.launcher_no_title_code);
            }
            setText(statusView, where);
            setButton(primaryButton, R.string.launcher_play, titleCode);
            secondaryButton.setVisibility(View.VISIBLE);
            setButton(secondaryButton, R.string.launcher_choose_again, true);
        } else {
            String ask = getString(R.string.launcher_choose);
            if (!titleCode) {
                ask += "\n\n" + getString(R.string.launcher_no_title_code);
            }
            setText(statusView, ask);
            setButton(primaryButton, R.string.launcher_choose_iso, true);
            secondaryButton.setVisibility(View.GONE);
        }
    }

    private void onPrimary() {
        if (installedGame() != null && hasTitleCode()) {
            startActivity(new Intent(this, MainActivity.class));
        } else {
            pickIso();
        }
    }

    // --- choosing the ISO ---

    private void pickIso() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            startActivityForResult(intent, REQUEST_ISO);
        } catch (ActivityNotFoundException exception) {
            showFailure(getString(R.string.launcher_no_picker), exception);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_ISO || resultCode != RESULT_OK || data == null
                || data.getData() == null) {
            return;  // the player backed out: nothing changed
        }
        installFrom(data.getData());
    }

    /** Extracts the picked image into private storage, then becomes ready to play. */
    private void installFrom(Uri iso) {
        if (busy) {
            return;
        }
        busy = true;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setButton(primaryButton, R.string.launcher_working, false);
        setButton(secondaryButton, R.string.launcher_working, false);
        progressBar.setVisibility(View.VISIBLE);
        progressBar.setIndeterminate(true);
        setText(statusView, getString(R.string.launcher_reading));

        worker.execute(() -> {
            try {
                String outcome = extractAndVerify(iso);
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    progressBar.setIndeterminate(false);
                    progressBar.setProgress(0);
                    Toast.makeText(this, outcome, Toast.LENGTH_LONG).show();
                    refresh();
                });
            } catch (IOException | RuntimeException failure) {
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    progressBar.setIndeterminate(false);
                    progressBar.setProgress(0);
                    showFailure(failure.getMessage() == null
                                        ? failure.getClass().getSimpleName() : failure.getMessage(),
                                failure);
                    refresh();
                });
            }
        });
    }

    private String extractAndVerify(Uri iso) throws IOException {
        File staging = staging();
        deleteRecursively(staging);
        Path stagingPath = staging.toPath();
        // The picker hands over a file descriptor; a channel on it is what reads the image at
        // arbitrary positions, straight from where the player's ISO lies.
        try (ParcelFileDescriptor descriptor = getContentResolver().openFileDescriptor(iso, "r")) {
            if (descriptor == null) {
                throw new IOException(getString(R.string.launcher_cannot_open));
            }
            try (FileInputStream input = new FileInputStream(descriptor.getFileDescriptor());
                 FileChannel channel = input.getChannel()) {
                XboxIsoExtractor.Inspection inspection = XboxIsoExtractor.inspect(channel);
                final long total = inspection.totalBytes;  // what the interface shows while copying
                long free = getFilesDir().getUsableSpace();
                if (free < total) {
                    throw new IOException(getString(R.string.launcher_no_space, total / (1024 * 1024),
                                                      free / (1024 * 1024)));
                }
                runOnUiThread(() -> {
                    progressBar.setIndeterminate(false);
                    setText(statusView, getString(R.string.launcher_extracting,
                                                  total / (1024 * 1024)));
                });
                XboxIsoExtractor.extract(channel, inspection, stagingPath,
                                         (copied, bytes, file) -> {
                                             if (bytes <= 0) {
                                                 return;
                                             }
                                             int progress = (int) Math.min(1000, copied * 1000 / bytes);
                                             runOnUiThread(() -> {
                                                 progressBar.setProgress(progress);
                                                 setText(statusView, getString(
                                                         R.string.launcher_extracting_file, file,
                                                         copied / (1024 * 1024),
                                                         bytes / (1024 * 1024)));
                                             });
                                         });
            }
        }
        String expected = expectedExecutableHash();
        if (expected != null) {
            runOnUiThread(() -> setText(statusView, getString(R.string.launcher_verifying)));
            String actual = sha256(stagingPath.resolve(XboxIsoExtractor.REQUIRED_FILE));
            if (!expected.equalsIgnoreCase(actual)) {
                deleteRecursively(staging);
                throw new IOException(getString(R.string.launcher_wrong_version, expected, actual));
            }
        }
        File game = privateGame();
        deleteRecursively(game);
        Files.move(stagingPath, game.toPath());
        return getString(R.string.launcher_installed, game.getAbsolutePath(),
                         expected == null ? getString(R.string.launcher_unverified)
                                          : getString(R.string.launcher_verified));
    }

    /**
     * The SHA-256 of the executable this APK's code was compiled from, or null when the build was
     * made without the game (then nothing can be checked, and there is no game code to run either).
     */
    private String expectedExecutableHash() {
        try (InputStream asset = getAssets().open(EXPECTED_HASH_ASSET)) {
            byte[] bytes = new byte[128];
            int read = asset.read(bytes);
            if (read <= 0) {
                return null;
            }
            String text = new String(bytes, 0, read).trim();
            int space = text.indexOf(' ');
            return (space < 0 ? text : text.substring(0, space)).toLowerCase(Locale.ROOT);
        } catch (IOException absent) {
            return null;
        }
    }

    private static String sha256(Path file) throws IOException {
        MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException exception) {
            throw new IOException("SHA-256 is unavailable", exception);
        }
        try (InputStream in = Files.newInputStream(file)) {
            byte[] buffer = new byte[1024 * 1024];
            int read;
            while ((read = in.read(buffer)) != -1) {
                digest.update(buffer, 0, read);
            }
        }
        StringBuilder hex = new StringBuilder();
        for (byte b : digest.digest()) {
            hex.append(String.format(Locale.ROOT, "%02x", b));
        }
        return hex.toString();
    }

    private static void deleteRecursively(File file) throws IOException {
        if (!file.exists()) {
            return;
        }
        Files.walk(file.toPath())
             .sorted(java.util.Comparator.reverseOrder())
             .forEach(path -> {
                 try {
                     Files.delete(path);
                 } catch (IOException exception) {
                     throw new RuntimeException(exception);
                 }
             });
    }

    private void showFailure(String message, Throwable cause) {
        if (cause != null) {
            android.util.Log.e("WoSLauncher", "setup failed", cause);
        }
        Toast.makeText(this, message, Toast.LENGTH_LONG).show();
    }
}
