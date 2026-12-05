package mobileapi;

public final class Mobileapi {
    static {
        System.loadLibrary("solarmobile");
    }

    private Mobileapi() {
    }

    public static Engine newEngine(String dataDirectory) {
        return new Engine(dataDirectory);
    }

    public static Engine newEngineWithCredentialStore(String dataDirectory, CredentialStore store) {
        return new Engine(dataDirectory, store);
    }

    public static native void applyMemoryBudget(long megabytes);

    public static native void releaseMemory();

    public static native String memoryReport();
}
