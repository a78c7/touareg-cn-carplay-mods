package org.dsi.ifc.audio;
import org.dsi.ifc.base.DSIListener;
public interface DSISoundListener extends DSIListener {
    void updatePresetEQList(int mask, int flag);
    void updatePresetPositionList(int mask, int flag);
    void updatePresetEQ(int c, int eq, int p, int flag);
    void updatePresetPosition(int c, int pos, int p, int flag);
}
