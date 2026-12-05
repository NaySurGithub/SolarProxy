package mobileapi;

public interface CredentialStore {
    void delete(String key) throws Exception;

    byte[] load(String key) throws Exception;

    void store(String key, byte[] data) throws Exception;
}
