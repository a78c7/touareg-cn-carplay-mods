package org.dsi.ifc.carcomfort;
import org.dsi.ifc.base.DSIListener;
public interface DSICarComfort {
    int ATTR_DOORLOCKINGVIEWOPTIONS = 5;
    int ATTR_DOORLOCKINGLOCKSTATUS = 7;
    int ATTR_DOORLOCKINGWINDOWSTATUS = 8;
    int ATTR_DOORLOCKINGCLBOOTOPEN = 10;
    int ATTR_DOORLOCKINGBOOTOPEN = 11;
    int ATTR_DOORLOCKINGBOOTCLOSE = 56;
    int ATTR_WIPERVIEWOPTIONS = 21;
    int ATTR_RDKVIEWOPTIONS = 33;
    int ATTR_RDKTIREDISPLAY = 37;
    int ATTR_MIRRORVIEWOPTIONS = 39;
    int ATTR_MIRRORFOLDING = 42;
    int ATTR_BRAKEVIEWOPTIONS = 45;
    int ATTR_SUNROOFFRONTVIEWOPTIONS = 71;
    int ATTR_SUNROOFFRONTSUNROOFSTATE = 73;
    int ATTR_SUNROOFFRONTBLINDSTATE = 75;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setDoorLockingClBootOpen(boolean open);
    void setDoorLockingBootOpen(boolean open);
}
