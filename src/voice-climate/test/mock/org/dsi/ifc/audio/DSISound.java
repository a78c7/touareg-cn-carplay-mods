package org.dsi.ifc.audio;
import org.dsi.ifc.base.DSIListener;
public interface DSISound {
    int ATTR_PRESETPOSITIONLIST = 44;
    int ATTR_PRESETEQLIST = 45;
    int ATTR_PRESETEQ = 1;
    int ATTR_PRESETPOSITION = 2;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setPresetEQ(int conn, int eq, int param);
    void setPresetPosition(int conn, int pos, int param);
}
