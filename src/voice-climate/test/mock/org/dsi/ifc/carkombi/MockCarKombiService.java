package org.dsi.ifc.carkombi;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;
public final class MockCarKombiService implements DSICarKombi {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.kombiListener = (DSICarKombiListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setHUDSystemOnOff(boolean on) { MockDsiEnv.record("hudOn(" + on + ")"); }
    public void setHUDBrightness(byte b) { MockDsiEnv.record("hudBright(" + b + ")"); }
    public void setHUDHeightAdjustment(byte h) { MockDsiEnv.record("hudHeight(" + h + ")"); }
    public void setHUDColour(int design, int col) { MockDsiEnv.record("hudColor(" + design + "," + col + ")"); }
}
