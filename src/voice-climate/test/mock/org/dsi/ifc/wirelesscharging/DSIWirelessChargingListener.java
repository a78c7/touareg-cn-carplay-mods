package org.dsi.ifc.wirelesscharging;
import org.dsi.ifc.base.DSIListener;
public interface DSIWirelessChargingListener extends DSIListener {
    void updateChargingInfo(int info, int flag);
    void updateBatteryLevel(int level, int flag);
}
