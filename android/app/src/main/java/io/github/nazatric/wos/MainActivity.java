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
 * The SDL activity with the two things the port adds: the folders the native side cannot learn by
 * itself, and the shared-storage permission the game files need.
 *
 * SDL starts the native main from onResume once the surface is ready. Until the player grants the
 * storage permission this onResume returns first, so the title does not start without its files.
 */
public class MainActivity extends SDLActivity {
    private static final int MAX_PERMISSION_PROMPTS = 3;
    private int prompts = 0;

    /** Passed to the native main, which writes them at the title layer under the player's config. */
    @Override
    protected String[] getArguments() {
        String files = getFilesDir().getAbsolutePath();
        String game = new File(Environment.getExternalStorageDirectory(), "WoS").getAbsolutePath();
        return new String[] {"--wos-host-root", files, "--wos-host-game", game};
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
        if (!hasStorageAccess() && prompts < MAX_PERMISSION_PROMPTS) {
            ++prompts;
            requestStorageAccess();
            return;
        }
        super.onResume();
    }
}
