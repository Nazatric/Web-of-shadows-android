package io.github.nazatric.wos;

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
 */
public class MainActivity extends SDLActivity {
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
}
