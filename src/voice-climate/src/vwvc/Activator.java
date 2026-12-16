// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import org.osgi.framework.BundleActivator;
import org.osgi.framework.BundleContext;

/**
 * VWVoiceClimate v1.0 OSGi 入口（MIB2+ / MH2p 途锐语音控车独立插件，slot 99）。
 * 纯自研 Java 1.4（J9 -jcl:foun11 兼容），零外部依赖，零 dio_manager 侵入。
 */
public final class Activator implements BundleActivator {
    private static volatile BundleContext bundleContext = null;

    static BundleContext getBundleContext() {
        return bundleContext;
    }

    public void start(BundleContext context) throws Exception {
        bundleContext = context;
        MonoTick.start();
        VoiceLog.log("VWVoiceClimate v2.1 Activator.start");
        try {
            if (ClimateController.isBypassed()) {
                VoiceLog.log("Safe-mode / bypass flag detected; VWVoiceClimate will not start");
                MonoTick.stopThread();
                return;
            }
            ClimateController.startService();
        } catch (Throwable t) {
            VoiceLog.log("Activator.start error: " + t);
        }
    }

    public void stop(BundleContext context) throws Exception {
        VoiceLog.log("VWVoiceClimate v2.1 Activator.stop");
        try {
            ClimateController.stopService();
        } catch (Throwable t) {
            VoiceLog.log("Activator.stop error: " + t);
        } finally {
            MonoTick.stopThread();
            bundleContext = null;
        }
    }
}
