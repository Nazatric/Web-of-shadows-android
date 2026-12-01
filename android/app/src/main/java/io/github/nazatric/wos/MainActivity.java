package io.github.nazatric.wos;

import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The SDL activity: the game itself. The launcher starts it once the game files are in place, so
 * the two things the native side cannot learn by itself are the folders, passed here.
 *
 * <p>The game runs from the folder the launcher extracted the ISO into; the folder players copied
 * the game to before the ISO flow existed (/storage/emulated/0/WoS) still works, and only that one
 * needs the shared storage permission, which this activity asks for until it is granted.
 */
public class MainActivity extends SDLActivity {
    private static final int MAX_PERMISSION_PROMPTS = 3;
    private static final String LEGACY_FOLDER = "WoS";
    private int prompts = 0;

    /** Passed to the native main, which writes them at the title layer under the player's config. */
    @Override
    protected String[] getArguments() {
        return new String[] {"--wos-host-root", getFilesDir().getAbsolutePath(),
                             "--wos-host-game", gameRoot().getAbsolutePath()};
    }

    @SuppressWarnings("deprecation")
    private File gameRoot() {
        File imported = new File(getFilesDir(), LauncherActivity.GAME_FOLDER);
        if (new File(imported, XboxIsoExtractor.REQUIRED_FILE).isFile()) {
            return imported;
        }
        return new File(Environment.getExternalStorageDirectory(), LEGACY_FOLDER);
    }

    private boolean usesLegacyFolder() {
        return LEGACY_FOLDER.equals(gameRoot().getName());
    }

    private boolean hasStorageAccess() {
        return Build.VERSION.SDK_INT < Build.VERSION_CODES.R || Environment.isExternalStorageManager();
    }

    private void requestStorageAccess() {
        Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
        intent.setData(Uri.parse("package:" + getPackageName()));
        try {
            startActivity(intent);
        } catch (ActivityNotFoundException e) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            } catch (ActivityNotFoundException ignored) {
                // No settings page: the title reports the missing game folder itself.
            }
        }
    }

    @Override
    protected void onResume() {
        // Only the shared storage folder needs a permission; the imported game is the app's own.
        if (usesLegacyFolder() && !hasStorageAccess() && prompts < MAX_PERMISSION_PROMPTS) {
            ++prompts;
            requestStorageAccess();
            return;
        }
        super.onResume();
    }
}
