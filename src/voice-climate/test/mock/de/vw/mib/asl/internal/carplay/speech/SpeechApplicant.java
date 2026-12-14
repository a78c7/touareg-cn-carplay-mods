package de.vw.mib.asl.internal.carplay.speech;

public final class SpeechApplicant {
    public volatile boolean siriActive = false;
    public volatile boolean wasSiriStartFlag = false;
    public volatile long asyncActivateDelayMs = 0L;
    public int prewarmCount = 0;
    public int startSiriCount = 0;
    public int stopSiriCount = 0;
    public int longReleasedCount = 0;
    public int pressWhileActiveCount = 0;

    public boolean isCarplayActive() { return siriActive; }
    public boolean wasSiriStart() { return wasSiriStartFlag; }
    public void setWasSiriStart(boolean v) { wasSiriStartFlag = v; }
    public void PrewarmSiri() { prewarmCount++; }
    public void readActivationState() {
        startSiriCount++;
        final long delay = asyncActivateDelayMs;
        if (delay <= 0L) {
            wasSiriStartFlag = true;
            siriActive = true;
        } else {
            Thread t = new Thread(new Runnable() {
                public void run() {
                    try { Thread.sleep(delay); } catch (InterruptedException ignored) { return; }
                    wasSiriStartFlag = true;
                    siriActive = true;
                }
            }, "mock-siri-async");
            t.setDaemon(true);
            t.start();
        }
    }
    public void StopSiri() {
        wasSiriStartFlag = false;
        stopSiriCount++;
    }
}
