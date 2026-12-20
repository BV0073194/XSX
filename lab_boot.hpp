#pragma once
// Independent page cipher and fixed known-answer boot test. No OSU keys.
namespace lab_boot
{
using Page = array<BYTE, 4096>;
using Block = array<BYTE, 16>;
extern "C" unsigned xsx_xts_masks(BYTE *, size_t, const BYTE *);

class Aes
{
    BCRYPT_KEY_HANDLE key{};

  public:
    explicit Aes(Block &material)
    {
        require(BCryptGenerateSymmetricKey(BCRYPT_AES_ECB_ALG_HANDLE, &key, nullptr, 0, material.data(),
                                           ULONG(material.size()), 0) == 0);
    }
    Aes(const Aes &) = delete;
    Aes &operator=(const Aes &) = delete;
    ~Aes()
    {
        BCryptDestroyKey(key);
    }
    void apply(BYTE *data, ULONG length, bool decrypt) const
    {
        ULONG actual{};
        auto op = decrypt ? BCryptDecrypt : BCryptEncrypt;
        require(op(key, data, length, nullptr, nullptr, 0, data, length, &actual, 0) == 0 && actual == length);
    }
};

class Xts128
{
    Aes data, tweak;

  public:
    Xts128(Block &first, Block &second) : data(first), tweak(second)
    {
        require(first != second);
    }
    void transform(Page &p, Block unit, bool decrypt) const
    {
        tweak.apply(unit.data(), 16, false);
        require(xsx_xts_masks(p.data(), p.size(), unit.data()));
        data.apply(p.data(), ULONG(p.size()), decrypt);
        require(xsx_xts_masks(p.data(), p.size(), unit.data()));
        SecureZeroMemory(unit.data(), unit.size());
    }
};

inline string hash(Page &page)
{
    BYTE digest[32]{};
    require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, page.data(), 4096, digest, 32) == 0);
    string result;
    constexpr char hex[] = "0123456789abcdef";
    for (auto b : digest)
    {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

// The test key and input are public constants. Never trust a digest from the input.
inline bool decode(const Xts128 &cipher, const Page &ciphertext, Block unit, Page &output)
{
    output = ciphertext;
    cipher.transform(output, unit, true);
    if (hash(output) == "227c774f530a23f841608a5208dc8c741852440d5fe672e216594621f4b05603")
        return true;
    SecureZeroMemory(output.data(), output.size());
    return false;
}

inline UINT64 startGuest(Machine64 &vm, Page &plain)
{
    vm.init(8);
    require(vm.ram_size >= 0x7000);
    // No VP is running. Remove the old RX mapping before populating the page.
    check(WHvUnmapGpaRange(vm.h, 0x5000, 4096));
    memcpy(vm.ram + 0x5000, plain.data(), 4096);
    SecureZeroMemory(plain.data(), plain.size());
    DWORD old{};
    require(VirtualProtect(vm.ram + 0x5000, 4096, PAGE_READONLY, &old) != 0);
    check(WHvMapGpaRange(vm.h, vm.ram + 0x5000, 0x5000, 4096, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute));
    auto words = reinterpret_cast<UINT32 *>(vm.ram + 0x6000);
    UINT64 resume{};
    for (unsigned i = 0; i < 8; ++i)
    {
        UINT32 challenge = 0;
        require(BCryptGenRandom(nullptr, reinterpret_cast<BYTE *>(&challenge), 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG) ==
                0);
        words[2 * i] = challenge;
        words[2 * i + 1] = ~(challenge ^ i);
        auto x = vm.step(i);
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.AccessInfo.IsWrite &&
                x.IoPortAccess.AccessInfo.AccessSize == 4 && x.IoPortAccess.PortNumber == 0xe9 && UINT32(x.IoPortAccess.Rax) == (challenge ^ i) &&
                words[2 * i + 1] == (challenge ^ i));
        if (!i)
            resume = x.VpContext.Rip + x.VpContext.InstructionLength;
        else
            require(resume == x.VpContext.Rip + x.VpContext.InstructionLength);
    }
    cout << "Eight WHP vCPUs executed the pinned lab page. No Xbox OS code was used." << endl;
    return resume;
}

inline int execute(Page &plain)
{
    Machine64 vm;
    startGuest(vm, plain);
    return 0;
}

inline int run()
{
    Block a{}, b{}, unit{};
    for (unsigned i = 0; i < 16; ++i)
    {
        a[i] = BYTE(i);
        b[i] = BYTE(i + 16);
    }
    unit[0] = 42;
    Xts128 cipher(a, b);
    // 0BSD guest: return challenge XOR CPU index via shared data and port E9.
    Page encrypted = {0x8b, 0x07, 0x31, 0xd8, 0x89, 0x47, 4, 0xe7, 0xe9, 0xf4};
    cipher.transform(encrypted, unit, false);
    // Independently generated using OpenSSL AES-128-XTS, unit 42 little endian.
    require(hash(encrypted) == "7d20f59a58b5f778e3e01ab8cf17633fadbff54ba1ada2873eb4c5961386b4bb");
    Page plain{};
    auto reject = [&](const Xts128 &c, Block u) {
        require(!decode(c, encrypted, u, plain));
        require(all_of(plain.begin(), plain.end(), [](BYTE v) { return v == 0; }));
    };
    auto wrong = unit;
    wrong[0]++;
    reject(cipher, wrong);
    reject(Xts128(b, a), unit);
    for (unsigned i : {0u, 2048u, 4095u})
    {
        encrypted[i] ^= 1;
        reject(cipher, unit);
        encrypted[i] ^= 1;
    }
    require(decode(cipher, encrypted, unit, plain));
    cout << "AES-128-XTS 4 KiB matches OpenSSL. Wrong key, wrong unit and three corruptions rejected." << endl;
    return execute(plain);
}
} // namespace lab_boot
