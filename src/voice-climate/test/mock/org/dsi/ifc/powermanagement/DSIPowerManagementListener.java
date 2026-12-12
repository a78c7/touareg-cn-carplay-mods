package org.dsi.ifc.powermanagement;
import org.dsi.ifc.base.DSIListener;
public interface DSIPowerManagementListener extends DSIListener {
    void updateClampSignal(ClampSignal cs, int flag);
    void updateCarLocked(boolean locked, int flag);
    void updateDriverDoorOpened(boolean opened, int flag);
}
