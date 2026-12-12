package de.vw.mib.asl.internal.carplay.speech;

public final class SpeechApplicant {
    public boolean siriActive = false;
    public int prewarmCount = 0;
    public int startSiriCount = 0;
    public int stopSiriCount = 0;

    public boolean isCarplayActive() { return siriActive; }
    public void PrewarmSiri() { prewarmCount++; }
    public void readActivationState() { startSiriCount++; siriActive = true; }
    public void StopSiri() { stopSiriCount++; siriActive = false; }
}
