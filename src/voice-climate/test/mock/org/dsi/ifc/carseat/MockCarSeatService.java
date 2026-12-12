package org.dsi.ifc.carseat;
import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;
public final class MockCarSeatService implements DSICarSeat {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.seatListener = (DSICarSeatListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setSeatMassageData(int pos, MassageData d) {
        MockDsiEnv.record("massage(" + pos + "," + d.program + "," + d.intensity + ")");
    }
    public void setSeatMassageSwitcher(int pos, boolean on) {
        MockDsiEnv.record("massageSw(" + pos + "," + on + ")");
    }
}
