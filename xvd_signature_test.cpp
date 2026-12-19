// Synthetic header and ephemeral key only. No private key is exported.
#include <windows.h>
#include <bcrypt.h>
#include <vector>
#include <iostream>
#include <stdexcept>
using namespace std;
static void require(bool ok){if(!ok)throw runtime_error("XVD signature test failed");}
#include "m26/verifier.hpp"
int main() try{
    BCRYPT_KEY_HANDLE signer{};
    require(BCryptGenerateKeyPair(BCRYPT_RSA_ALG_HANDLE,&signer,4096,0)==0);
    require(BCryptFinalizeKeyPair(signer,0)==0);
    ULONG used{};
    vector<BYTE> blob(544);
    require(BCryptExportKey(signer,nullptr,BCRYPT_RSAPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&used,0)==0);
    blob.resize(used);
    xvd::PublicKey key;
    require(key.import(blob));
    xvd::PublicKey bad;
    blob[0]^=1;
    require(!bad.import(blob));
    BYTE header[4096]{},hash[32]{};
    memcpy(header+512,"msft-xvd",8);
    header[524]=3;
    require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,header+512,3584,hash,32)==0);
    BCRYPT_PSS_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM,32};
    auto status=BCryptSignHash(signer,&padding,hash,32,header,512,&used,BCRYPT_PAD_PSS);
    BCryptDestroyKey(signer);
    require(status==0 && used==512 && key.matches(header,sizeof header));
    const m26::XvdHeader xvdPage{header, sizeof header};
    using enum m26::Comparison;
    require(m26::verify(xvdPage, &key) == Match);
    require(m26::verify(xvdPage, nullptr) == Unchecked);
    require(m26::verify(xvdPage, &bad) == InvalidKey);
    require(m26::verify(m26::XvdHeader{header,4095}, &key) == InvalidHeader);
    vector<BYTE> edKey(32);
    require(!bad.import(edKey));
    require(!key.matches(header,4095));
    for(unsigned i:{0u,511u,512u,576u,4095u}){
        header[i]^=1;
        require(!key.matches(header,sizeof header));
        require(m26::verify(xvdPage,&key) == (i==512 ? InvalidHeader : Mismatch));
        header[i]^=1;
    }
    cout<<"Synthetic RSA-4096 PSS header verified. Mutated signature and header rejected."<<endl;
    return 0;
}catch(const exception& e){cerr<<e.what()<<endl;return 1;}
