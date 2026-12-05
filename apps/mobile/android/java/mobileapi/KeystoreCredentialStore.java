package mobileapi;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.Charset;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.util.regex.Pattern;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

public final class KeystoreCredentialStore implements CredentialStore {
    private static final String PROVIDER = "AndroidKeyStore";
    private static final String DEFAULT_ALIAS = "solar_credentials";
    private static final String TRANSFORMATION = "AES/GCM/NoPadding";
    private static final byte FORMAT_VERSION = 1;
    private static final int IV_SIZE = 12;
    private static final int TAG_BITS = 128;
    private static final Pattern KEY_PATTERN = Pattern.compile("[A-Za-z0-9_-]{1,128}");
    private static final Charset UTF_8 = Charset.forName("UTF-8");
    private static final Object KEY_LOCK = new Object();

    private final File directory;
    private final String alias;
    private final Object lock = new Object();

    public KeystoreCredentialStore(File directory) {
        this(directory, DEFAULT_ALIAS);
    }

    public KeystoreCredentialStore(File directory, String alias) {
        if (directory == null || alias == null || alias.isEmpty()) {
            throw new IllegalArgumentException("directory and alias are required");
        }
        this.directory = directory;
        this.alias = alias;
    }

    @Override
    public byte[] load(String key) throws Exception {
        File file = fileFor(key);
        synchronized (lock) {
            if (!file.isFile()) {
                return null;
            }
            byte[] content = readFully(file);
            try {
                return decrypt(key, content);
            } catch (GeneralSecurityException | IllegalArgumentException unreadable) {
                file.delete();
                return null;
            }
        }
    }

    @Override
    public void store(String key, byte[] data) throws Exception {
        File file = fileFor(key);
        byte[] content = encrypt(key, data == null ? new byte[0] : data);
        synchronized (lock) {
            if (!directory.isDirectory() && !directory.mkdirs() && !directory.isDirectory()) {
                throw new IOException("Could not create " + directory);
            }
            File temporary = new File(directory, file.getName() + ".tmp");
            FileOutputStream output = new FileOutputStream(temporary);
            try {
                output.write(content);
                output.getFD().sync();
            } finally {
                output.close();
            }
            if (!temporary.renameTo(file)) {
                temporary.delete();
                throw new IOException("Could not save " + key);
            }
        }
    }

    @Override
    public void delete(String key) throws Exception {
        File file = fileFor(key);
        synchronized (lock) {
            if (file.exists() && !file.delete()) {
                throw new IOException("Could not delete " + key);
            }
        }
    }

    private File fileFor(String key) {
        if (key == null || !KEY_PATTERN.matcher(key).matches()) {
            throw new IllegalArgumentException("Invalid credential name");
        }
        return new File(directory, key + ".bin");
    }

    private byte[] encrypt(String key, byte[] plaintext) throws GeneralSecurityException {
        Cipher cipher = Cipher.getInstance(TRANSFORMATION);
        cipher.init(Cipher.ENCRYPT_MODE, secretKey());
        cipher.updateAAD(key.getBytes(UTF_8));
        byte[] iv = cipher.getIV();
        byte[] ciphertext = cipher.doFinal(plaintext);
        if (iv == null || iv.length != IV_SIZE) {
            throw new GeneralSecurityException("Unexpected IV length");
        }
        byte[] content = new byte[1 + IV_SIZE + ciphertext.length];
        content[0] = FORMAT_VERSION;
        System.arraycopy(iv, 0, content, 1, IV_SIZE);
        System.arraycopy(ciphertext, 0, content, 1 + IV_SIZE, ciphertext.length);
        return content;
    }

    private byte[] decrypt(String key, byte[] content) throws GeneralSecurityException {
        if (content.length < 1 + IV_SIZE + TAG_BITS / 8 || content[0] != FORMAT_VERSION) {
            throw new GeneralSecurityException("Unsupported credential format");
        }
        Cipher cipher = Cipher.getInstance(TRANSFORMATION);
        cipher.init(Cipher.DECRYPT_MODE, existingKey(), new GCMParameterSpec(TAG_BITS, content, 1, IV_SIZE));
        cipher.updateAAD(key.getBytes(UTF_8));
        return cipher.doFinal(content, 1 + IV_SIZE, content.length - 1 - IV_SIZE);
    }

    private SecretKey findKey() throws GeneralSecurityException {
        try {
            KeyStore keyStore = KeyStore.getInstance(PROVIDER);
            keyStore.load(null);
            if (!keyStore.containsAlias(alias)) {
                return null;
            }
            KeyStore.Entry entry = keyStore.getEntry(alias, null);
            if (!(entry instanceof KeyStore.SecretKeyEntry)) {
                throw new GeneralSecurityException("Credential key has an unexpected type");
            }
            return ((KeyStore.SecretKeyEntry) entry).getSecretKey();
        } catch (IOException failure) {
            throw new GeneralSecurityException(failure);
        }
    }

    private SecretKey existingKey() throws GeneralSecurityException {
        SecretKey key = findKey();
        if (key == null) {
            throw new GeneralSecurityException("Credential key is missing");
        }
        return key;
    }

    private SecretKey secretKey() throws GeneralSecurityException {
        synchronized (KEY_LOCK) {
            SecretKey existing = findKey();
            if (existing != null) {
                return existing;
            }
            KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, PROVIDER);
            generator.init(new KeyGenParameterSpec.Builder(alias,
                    KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .setKeySize(256)
                    .setRandomizedEncryptionRequired(true)
                    .build());
            return generator.generateKey();
        }
    }

    private static byte[] readFully(File file) throws IOException {
        InputStream input = new FileInputStream(file);
        try {
            ByteArrayOutputStream output = new ByteArrayOutputStream((int) Math.max(64, file.length()));
            byte[] buffer = new byte[4096];
            int read;
            while ((read = input.read(buffer)) != -1) {
                output.write(buffer, 0, read);
            }
            return output.toByteArray();
        } finally {
            input.close();
        }
    }
}
