package org.dsi.ifc.careco;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;
public final class MockCarEcoService implements DSICarEco {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.ecoListener = (DSICarEcoListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setEAStartStop(boolean on) { MockDsiEnv.record("startStop(" + on + ")"); }
}
