package org.dsi.ifc.wirelesscharging;
import org.dsi.ifc.base.DSIListener;
public interface DSIWirelessCharging {
    int ATTR_CHARGINGINFO = 1;
    int ATTR_BATTERYLEVEL = 2;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
