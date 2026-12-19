#pragma once
namespace m25
{
// Only the three build-pinned research artifacts are eligible for this provider.
// The SSD stays exclusively open until the WHP workers have shut down.
inline bool valid(const m20::Package &image, const m20::Package &expected)
{
    return m26::verify(m26::ResearchPage{image}, expected, m17::authenticate);
}

inline int start(bool test, unsigned gib, bool bound = false)
{
    if (!test)
        require(_setmode(_fileno(stdout), _O_BINARY) != -1 &&
                GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE);
    const auto os = m20::package(), service = m21::package();
    if (test)
    {
        auto damaged = os;
        damaged[512] ^= 1;
        require(!valid(damaged,os) && !valid(service,os));
        damaged = service;
        damaged[0] ^= 1;
        require(!valid(damaged,service));
        damaged = service;
        damaged[32] ^= 1;
        require(!valid(damaged,service));
        puts("PASS Changed payload, root, signature and substituted stage denied");
    }
    if (test && bound)
    {
        m27::ResearchTrustProvider researchProvider(m17::version);
        m27::XboxTrustProvider xboxProvider;
        m27::BootPolicy policy;
        // Cross-domain credential denial: Ed25519 research receipts cannot authorize Xbox execution.
        const auto researchReceipt =
            researchProvider.attest(0, m27::TrustDomain::ResearchEd25519, m17::lab::payload, true);
        const auto crossClaim =
            researchProvider.attest(0, m27::TrustDomain::XboxRsa4096, m17::lab::payload, true);
        const auto kernelHash = m17::digest(m17::lab::payload);
        require(policy.evaluate(researchReceipt, m27::TrustDomain::ResearchEd25519, 0, m17::version, kernelHash)
                    .authorized);
        require(!policy.evaluate(researchReceipt, m27::TrustDomain::XboxRsa4096, 0, m17::version, kernelHash)
                     .authorized);
        require(!crossClaim.publisherTrusted &&
                !policy.canExecuteXbox(crossClaim, 0, m17::version, kernelHash, true));
        // Even a matched RSA comparison key cannot establish publisher trust or platform availability.
        const auto noKey = xboxProvider.assess(10, false, false);
        const auto matched = xboxProvider.assess(10, true, true);
        const auto invalidKey = xboxProvider.assess(9, true, false);
        require(noKey.media == m27::DecisionStatus::MediaVerified &&
                noKey.signature == m27::DecisionStatus::KeyUnavailable &&
                noKey.publisher == m27::DecisionStatus::PublisherUntrusted &&
                noKey.platform == m27::DecisionStatus::PlatformUnavailable && !noKey.executionAuthorized);
        require(matched.signature == m27::DecisionStatus::SignatureMatched &&
                matched.publisher == m27::DecisionStatus::PublisherUntrusted && !matched.executionAuthorized);
        require(invalidKey.signature == m27::DecisionStatus::SignatureInvalid && !invalidKey.executionAuthorized);
        const auto xboxReceipt = xboxProvider.attest(0, m17::version, kernelHash, sizeof m17::lab::payload, 10, true, true);
        require(!policy.canExecuteXbox(xboxReceipt, 0, m17::version, kernelHash, false));
        require(!policy.canExecuteXbox(xboxReceipt, 0, m17::version, kernelHash, true));
        // Media session rejects mutation and double-sealing.
        m27::MediaSession mediaCheck;
        require(mediaCheck.seal(0, m27::TrustDomain::ResearchEd25519, m17::lab::payload));
        require(!mediaCheck.seal(0, m27::TrustDomain::ResearchEd25519, m17::lab::payload));
        require(mediaCheck.verify(0, m27::TrustDomain::ResearchEd25519, m17::lab::payload));
        require(!mediaCheck.verify(0, m27::TrustDomain::XboxRsa4096, m17::lab::payload));
        vector<BYTE> mutated(std::begin(m17::lab::payload), std::end(m17::lab::payload));
        mutated[0] ^= 1;
        require(!mediaCheck.verify(0, m27::TrustDomain::ResearchEd25519, mutated));
        puts("PASS M27 policy denied cross-domain, untrusted Xbox, matched-without-trust, and mutated media");

        // Exercise the real DMA corruption fixture after a clean preflight.
        m18::Runtime damaged(true, true, m20::Mode::Corrupt, gib);
        m27::AuthorizedHandoff gate(m17::version, m17::lab::payload, os, service, researchProvider, false);
        require(!damaged.boot(&gate) && !gate.complete());
        require(!reinterpret_cast<m17::U64 *>(damaged.p.vm.ram + 0x4000)[m21::entry / m17::page]);
        puts("PASS Changed service DMA blocked before executable mapping");
    }
    m18::Runtime session(test,true,m20::Mode::Live,gib);
    vector<BYTE> kernelBytes(sizeof m17::lab::payload);
    session.ssd.f.transfer(m18::SSD::system,kernelBytes.data(),DWORD(kernelBytes.size()));
    m20::Package second{}, third{};
    session.ssd.f.transfer(m20::slot,second.data(),DWORD(second.size()));
    session.ssd.f.transfer(m21::slot,third.data(),DWORD(third.size()));
    if (!session.manager.policy.evaluate(kernelBytes,m17::version).accepted ||
        !valid(second,os) || !valid(third,service))
    {
        puts("REJECT Research SSD authentication failed before kernel entry");
        return 9;
    }
    puts("PROVIDER Research SSD / 3 signed stages verified / Xbox media excluded");
    // Runtime revalidates the actual DMA bytes before each executable mapping.
    if (bound)
    {
        m27::ResearchTrustProvider researchProvider(m17::version);
        if (test)
        {
            m27::AuthorizedHandoff trial(m17::version, kernelBytes, second, third, researchProvider, false);
            require(!trial.begin(1, second) && !trial.observed(0, 0));
            require(!trial.authorize(0, kernelBytes, m27::TrustDomain::XboxRsa4096).authorized);
            require(trial.begin(0, kernelBytes) && !trial.begin(0, kernelBytes));
            for (unsigned i = 0; i < 7; ++i)
                require(trial.observed(0, i));
            require(!trial.observed(0, 0) && !trial.observed(0, 8) && !trial.begin(1, second));
            require(trial.observed(0, 7) && !trial.begin(0, kernelBytes));
            auto changed = second;
            changed[512] ^= 1;
            require(!trial.begin(1, changed) && !trial.begin(1, third) && !trial.complete());
            puts("PASS Handoff rejected changed bytes, cross-domain, wrong order, replay and incomplete VP evidence");
        }
        m27::AuthorizedHandoff chain(m17::version, kernelBytes, second, third, researchProvider, true);
        if (!session.boot(&chain) || !chain.complete())
            return 9;
        puts("COMMITTED Research handoff verified / 3 stages / 24 VP entries");
        m27::Telemetry::emitState(m27::TrustDomain::XboxRsa4096, "publisher",
                                  m27::DecisionStatus::PublisherUntrusted, "trust_anchor_absent");
        m27::Telemetry::emitState(m27::TrustDomain::XboxRsa4096, "platform",
                                  m27::DecisionStatus::PlatformUnavailable, "services_absent");
        fflush(stdout);
    }
    else
        require(session.boot()!=0);
    session.run(test);
    return 0;
}
}
