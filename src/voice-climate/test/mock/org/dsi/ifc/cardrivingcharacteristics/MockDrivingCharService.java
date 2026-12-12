package org.dsi.ifc.cardrivingcharacteristics;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;
public final class MockDrivingCharService implements DSICarDrivingCharacteristics {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.driveListener = (DSICarDrivingCharacteristicsListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setCharismaActiveProfile(int p) { MockDsiEnv.record("driveMode(" + p + ")"); }
    public void setSuspensionControlLiftMode(boolean on) { MockDsiEnv.record("suspLift(" + on + ")"); }
    public void setSuspensionControlLoadingMode(boolean on) { MockDsiEnv.record("suspLoading(" + on + ")"); }
}
