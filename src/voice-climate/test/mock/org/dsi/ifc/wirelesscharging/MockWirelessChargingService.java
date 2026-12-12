package org.dsi.ifc.wirelesscharging;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;

public final class MockWirelessChargingService implements DSIWirelessCharging {
    public void setNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.wlcSetCount++;
        if (l instanceof DSIWirelessChargingListener) {
            DSIWirelessChargingListener wl = (DSIWirelessChargingListener) l;
            wl.updateChargingInfo(4, 1);
            wl.updateBatteryLevel(86, 1);
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.wlcClearCount++;
    }
}
