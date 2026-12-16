package de.vw.mib.dsi.carcomfort;

import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;

public final class MockMibCarComfortService implements DSICarComfort {
    public static DSICarComfortListener lastListener = null;

    public void setNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.readback(l, attrs)) return;
        lastListener = (DSICarComfortListener) l;
        MockDsiEnv.record("mibComfortSub(" + (attrs != null ? attrs.length : 0) + ")");
    }
    public void clearNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.clearReadback(l)) return;
    }
    public void setDoorLockingClBootOpen(boolean open) {
        MockDsiEnv.record("mibClBootOpen(" + open + ")");
    }
    public void setDoorLockingBootOpen(boolean open) {
        MockDsiEnv.record("mibEasyOpenSetting(" + open + ")");
    }
}
