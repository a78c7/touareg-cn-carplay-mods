package de.vw.mib.display;

public interface DisplayManagementService {
    void showDisplayables(int displayId, int[] displayables);
    void setUpdateRate(int displayId, int rate, DisplayManagementResponse response);
}
