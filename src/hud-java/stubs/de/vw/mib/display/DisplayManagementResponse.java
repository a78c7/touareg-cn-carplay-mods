package de.vw.mib.display;

public interface DisplayManagementResponse {
    void finished(int result);
    void setResult(int[] result);
    void setResult(int result);
}
