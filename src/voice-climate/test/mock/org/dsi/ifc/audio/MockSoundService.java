package org.dsi.ifc.audio;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;
public final class MockSoundService implements DSISound {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.soundListener = (DSISoundListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setPresetEQ(int c, int eq, int p) { MockDsiEnv.record("soundEq(" + c + "," + eq + ")"); }
    public void setPresetPosition(int c, int pos, int p) { MockDsiEnv.record("soundPos(" + c + "," + pos + ")"); }
}
