package de.vw.mib.dsi.carcomfort;

import org.dsi.ifc.base.DSIListener;

public interface DSICarComfort {
    int ATTR_RDKTIREDISPLAY = 37;
    int ATTR_DOORLOCKINGVIEWOPTIONS = 5;
    int ATTR_DOORLOCKINGCLBOOTOPEN = 10;
    int ATTR_DOORLOCKINGBOOTOPEN = 11;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setDoorLockingClBootOpen(boolean open);
    void setDoorLockingBootOpen(boolean open);
}
