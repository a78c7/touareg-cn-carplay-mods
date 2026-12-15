package de.vw.mib.dsi.carcomfort;

import org.dsi.ifc.base.DSIListener;

public interface DSICarComfortListener extends DSIListener {
    void updateRDKTireDisplay(org.dsi.ifc.carcomfort.RDKTireDisplayData d, int flag);
    void updateDoorLockingViewOptions(org.dsi.ifc.carcomfort.DoorLockingViewOptions vo, int validFlag);
    void updateDoorLockingClBootOpen(boolean open, int validFlag);
    void updateDoorLockingBootOpen(boolean open, int validFlag);
}
