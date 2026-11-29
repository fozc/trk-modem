# Boot and Update Checklist

## Boot validation

- The bootloader validates the selected image completely (header and full body) before every handoff, or the design documents why a cached result is safe.
- The vector table is sane before jumping: initial stack pointer inside RAM, reset handler inside the image region with the Thumb bit set.
- Slot selection cannot choose an invalid, partially written or unconfirmed image when a valid one exists.
- When no valid image exists, the bootloader enters a defined recovery mode instead of jumping or looping.
- Boot attempts of a new image are counted; a new image that does not confirm itself is abandoned after a bounded number of attempts.

## Handoff

- Interrupts are disabled and pending interrupts cleared; peripherals, DMA and timers used by the bootloader are stopped or reset.
- Clocks and caches are left in the state the application expects, or the application does not rely on them.
- VTOR is set to the application vector table; MSP is loaded from it; the jump uses the reset handler address.
- Privilege, stack selection (MSP/PSP) and, on TrustZone devices, the security state are correct for the application.
- The application's linker script and VTOR setup match the bootloader's slot address.

## Image validation

- Authenticity as required (signature over header and body with a key the attacker cannot replace); integrity at least (hash or CRC over header and body).
- The check covers exactly the bytes that are booted; length and offsets from the header are bounded by the slot size before use.
- Verification reads back the stored image from Flash after writing, not the receive buffer (no time-of-check to time-of-use gap).
- Target or board identifier prevents installing an image built for other hardware.
- Version comparison implements anti-rollback when required; the stored minimum version cannot be lowered by the update path.
- A rejected image never damages the running or fallback image.

## Update robustness

- A power loss at any erase/write/metadata step leaves a bootable state (old image, new image or recovery mode).
- Metadata that selects the active slot is written last and atomically (or with a copy and sequence scheme).
- The new image is confirmed only after it has started and passed its own checks; the watchdog covers the unconfirmed first boot.
- Flash erase/write respects write granularity, alignment and the sectors reserved for the bootloader and configuration.
- The update cannot run with too low supply voltage when brown-out information is available.

## Transfer path

- The receive protocol bounds every length and offset before writing to Flash (deep parsing review: `protocol-conformance-auditor`, `embedded-c-runtime-safety-auditor`).
- Writes outside the target slot are impossible, including through crafted offsets.
- Timeouts and aborts return to a defined state and leave the running image intact.
- Update commands that change state require the authentication the project requires.

## Keys and secrets

- No private signing key is present in the firmware or the repository build output for production.
- The public key or key hash is stored where the update path cannot change it (bootloader region, OTP, write-protected area).
- Development keys are distinguishable from production keys, and the release flow prevents shipping development keys.
- Secrets are not logged, not left in RAM buffers longer than needed, and cleared with a non-optimizable method.

## Protection and debug

- Bootloader region and key storage are write-protected in production.
- Readout protection and debug lock levels for production, and how they are applied, are documented.
- No debug command, test hook or backdoor in release builds bypasses validation, protection or authentication.
- The behavior when protection levels are changed (mass erase, key loss) is known and documented.
