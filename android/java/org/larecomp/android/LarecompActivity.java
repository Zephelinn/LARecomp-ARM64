package org.larecomp.android;

import android.content.Context;
import android.content.Intent;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/**
 * SDL3's activity with LARecomp's libraries. SDL3 itself is linked statically into the ReXGlue runtime
 * (librexruntime*.so, which holds SDL's JNI_OnLoad), so there is no libSDL3.so; libmain.so is the game and its
 * SDL_main the entry point. The GPU plugin (librexgpu-xenos*.so) is loaded by the runtime itself, by name.
 */
public class LarecompActivity extends SDLActivity {
    private WifiManager.MulticastLock multicastLock;

    @Override
    protected String[] getLibraries() {
        return new String[] { "c++_shared", BuildConfigNames.RUNTIME, "main" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // a race with no touch input must not let the screen time out
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        // online play on the local network: many devices drop broadcasts to an app that holds no multicast lock, and
        // devices find the game's relay with one (relay_host.cpp, the SDK's mcla_online.cpp)
        try {
            WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wifi != null) {
                multicastLock = wifi.createMulticastLock("larecomp-online");
                multicastLock.setReferenceCounted(false);
                multicastLock.acquire();
            }
        } catch (RuntimeException e) {
            multicastLock = null;
        }
    }

    /**
     * Starts the activity again in a new process and ends this one. Called by the game through JNI
     * (src/mc_engine/online/online_garage.cpp) to switch between the career and the online garage.
     */
    public void restartApp() {
        Intent intent = Intent.makeRestartActivityTask(getComponentName());
        startActivity(intent);
        Runtime.getRuntime().exit(0);
    }

    @Override
    protected void onDestroy() {
        if (multicastLock != null && multicastLock.isHeld()) {
            multicastLock.release();
        }
        super.onDestroy();
    }
}
