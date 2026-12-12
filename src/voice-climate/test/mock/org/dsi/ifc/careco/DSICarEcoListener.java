package org.dsi.ifc.careco;
import org.dsi.ifc.base.DSIListener;
public interface DSICarEcoListener extends DSIListener {
    void updateEAViewOptions(EAViewOptions vo, int flag);
    void updateStartStopViewOptions(StartStopViewOptions vo, int flag);
    void updateEAStartStop(boolean on, int flag);
    void updateStartStopState(int state, int flag);
}
