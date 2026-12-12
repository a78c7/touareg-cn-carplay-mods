package org.dsi.ifc.powermanagement;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;

public final class MockPowerManagementService implements DSIPowerManagement {
    public void setNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.pmSetCount++;
        if (l instanceof DSIPowerManagementListener) {
            DSIPowerManagementListener pl = (DSIPowerManagementListener) l;
            ClampSignal cs = new ClampSignal();
            cs.clampS = true;
            cs.clamp15 = true;
            pl.updateClampSignal(cs, 1);

            // 先推一次有效态 valid=1，再推一次无效态 valid=2，验证历史有效值不被覆盖
            pl.updateCarLocked(false, 1);
            pl.updateCarLocked(true, 2);
            // 仅推 valid=2 验证未生效状态保留 lastValid=2
            pl.updateDriverDoorOpened(false, 2);
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.pmClearCount++;
    }
}
