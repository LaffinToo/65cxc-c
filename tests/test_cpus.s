; cpus.tini gating test: SED is disabled on cpu=nes (2A03, no decimal
; mode), so assembling this under --cpu 2a03 / --profile nes (cpu=2a03) must FAIL,
; while --cpu 65c02 (and a plain 65C02 default) must succeed.
        .org $0800
        sed
        cld
        bra ok
ok:     rts
