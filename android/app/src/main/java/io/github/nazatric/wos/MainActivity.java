package io.github.nazatric.wos;

import android.content.pm.ActivityInfo;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The SDL activity: the game itself, in its own process (the manifest's android:process) so that
 * the launcher stays alive behind it and can copy the device's log when it dies.
 *
 * <p>The game runs from WOB/game and keeps its files in WOB (both from {@link Places}); the
 * launcher has the storage access granted and the folders made before it starts this activity.
 *
 * <p>SDL's Java side loads the shared libraries by name, "SDL3" by default. The SDK's build names
 * every library with its build type's postfix (libSDL3rd.so for RelWithDebInfo, the same "rd" as
 * the SDK's modules carry), so the name is read from the folder Android put the libraries in.
 *
 * <p>The game is played fullscreen: {@link #enterImmersiveMode()} hides the status bar and the
 * navigation bar (the gesture pill included), keeps the screen on, and draws under the camera
 * cutout. SDL only does this when native code asks it to, and the host does not link SDL, so the
 * activity does it itself, again whenever the window regains focus (a permission prompt, a
 * notification or a dialog takes the system out of immersive mode).
 */
public class MainActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        enterImmersiveMode();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            enterImmersiveMode();
        }
    }

    /**
     * The game is played in landscape only. SDL asks the system for the player's current orientation
     * whenever the window is resizable and nobody said which way it goes (its default for an Android
     * window), which silently overrides the manifest's sensorLandscape; this answers that request
     * with landscape instead, whatever way the phone is held.
     */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE);
    }

    @Override
    public void loadLibraries() {
        File logs = Places.logs();
        try {
            super.loadLibraries();
            SetupLog.log(logs, "native libraries loaded from %s (SDL as %s)",
                         getApplicationInfo().nativeLibraryDir, sdlLibraryName());
        } catch (Throwable failure) {
            // SDL shows its own dialog; the log is for the player to send.
            SetupLog.log(logs, failure, "loading the native libraries failed: %s", failure.getMessage());
            SetupLog.snapshotLogcat(logs);
            throw failure;
        }
    }

    /** SDL first (by the name it has in this APK), then the host library with SDL_main. */
    @Override
    protected String[] getLibraries() {
        return new String[] {sdlLibraryName(), "main"};
    }

    /** The file name Android extracted SDL as, without "lib" and ".so": SDL3, or SDL3rd. */
    private String sdlLibraryName() {
        String[] files = new File(getApplicationInfo().nativeLibraryDir).list();
        if (files != null) {
            for (String file : files) {
                if (file.startsWith("libSDL3") && file.endsWith(".so")) {
                    return file.substring("lib".length(), file.length() - ".so".length());
                }
            }
        }
        return "SDL3";
    }

    /** Passed to the native main, which writes them at the title layer under the player's config. */
    @Override
    protected String[] getArguments() {
        return new String[] {"--wos-host-root", Places.root().getAbsolutePath(),
                             "--wos-host-game", Places.game().getAbsolutePath()};
    }

    /**
     * Sticky immersive mode: neither bar is shown, the game covers the whole panel, and a swipe
     * from an edge only shows the bars for a moment (the system then needs a second swipe to act,
     * so an accidental swipe does not leave the game).
     */
    private void enterImmersiveMode() {
        Window window = getWindow();
        if (window == null) {
            return;
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 30 /* Android 11 */) {
            // The content lays out behind the bars and the cutout rather than inside a safe area.
            window.setDecorFitsSystemWindows(false);
            WindowManager.LayoutParams attributes = window.getAttributes();
            attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            window.setAttributes(attributes);
            WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            // Android 8 to 10 (minSdk 26): the flags immersive mode was made of.
            if (Build.VERSION.SDK_INT >= 28 /* Android 9 */) {
                WindowManager.LayoutParams attributes = window.getAttributes();
                attributes.layoutInDisplayCutoutMode =
                        WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                window.setAttributes(attributes);
            }
            window.getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }
}
