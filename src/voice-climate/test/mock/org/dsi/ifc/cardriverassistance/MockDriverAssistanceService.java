package org.dsi.ifc.cardriverassistance;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarViewOption;
import vwvc.MockDsiEnv;

public final class MockDriverAssistanceService implements DSICarDriverAssistance {
    public void setNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.daSetCount++;
        if (l instanceof DSICarDriverAssistanceListener) {
            DSICarDriverAssistanceListener dl = (DSICarDriverAssistanceListener) l;
            NVViewOptions nvo = new NVViewOptions();
            nvo.activation = new CarViewOption(0, 8);
            nvo.system = new CarViewOption(0, 8);
            nvo.configuration = new NVConfiguration();
            nvo.configuration.installationHUDDisplay = false;
            dl.updateNVViewOptions(nvo, 1);

            SWAViewOptions svo = new SWAViewOptions();
            svo.system = new CarViewOption(2, 0);
            svo.rcta = new CarViewOption(2, 0);
            svo.exitAssist = new CarViewOption(2, 0);
            dl.updateSWAViewOptions(svo, 1);

            LDWHCAViewOptions lvo = new LDWHCAViewOptions();
            lvo.ldwhcaSystemOnOff = new CarViewOption(2, 0);
            lvo.ldwOnOff = new CarViewOption(2, 0);
            dl.updateLDWHCAViewOptions(lvo, 1);
            dl.updateLDWHCASystemOnOff(true, 1);

            ACCViewOptions avo = new ACCViewOptions();
            avo.drivingProgram = new CarViewOption(2, 0);
            avo.timegap = new CarViewOption(2, 0);
            dl.updateACCViewOptions(avo, 1);
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.daClearCount++;
    }
}
