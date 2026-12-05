import CSolarEngine
import Foundation

#if canImport(Security)
import Security

enum KeychainStore {
    private static let service = "com.solarproxy.desktop.credentials"

    fileprivate static func query(_ key: String) -> [String: Any] {
        [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: key,
        ]
    }

    static func callbacks() -> solar_credential_store {
        solar_credential_store(
            context: nil,
            load: { _, key, data, size in
                var request = KeychainStore.query(String(cString: key!))
                request[kSecReturnData as String] = true
                request[kSecMatchLimit as String] = kSecMatchLimitOne
                var result: CFTypeRef?
                let status = SecItemCopyMatching(request as CFDictionary, &result)
                if status == errSecItemNotFound {
                    data!.pointee = nil
                    return 0
                }
                guard status == errSecSuccess, let bytes = result as? Data else { return 1 }
                let copy = malloc(max(bytes.count, 1))!.assumingMemoryBound(to: UInt8.self)
                bytes.copyBytes(to: copy, count: bytes.count)
                data!.pointee = copy
                size!.pointee = bytes.count
                return 0
            },
            store: { _, key, data, size in
                let item = KeychainStore.query(String(cString: key!))
                let bytes = Data(bytes: data!, count: size)
                let attributes = [kSecValueData as String: bytes]
                var status = SecItemUpdate(item as CFDictionary, attributes as CFDictionary)
                if status == errSecItemNotFound {
                    status = SecItemAdd(item.merging(attributes) { $1 } as CFDictionary, nil)
                }
                return status == errSecSuccess ? 0 : 1
            },
            remove: { _, key in
                let status = SecItemDelete(KeychainStore.query(String(cString: key!)) as CFDictionary)
                return status == errSecSuccess || status == errSecItemNotFound ? 0 : 1
            },
            release: nil
        )
    }
}
#endif
