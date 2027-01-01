# SUELO experimental firmware releases

- Source is GitHub `suelo-firmware`; OTA distribution is `suelo-awg-ota`.
- Commit related changes on the integration branch and use the existing Compile firmware workflow. Review affected host tests and all compile targets; do focused field validation of changed behavior.
- Explicitly select the device and successful same-repository push/workflow compilation run in **Publish selected OTA candidate**. No separate main approval run or manual SHA entry. The existing publication script verifies the generated manifest, image size and SHA-256 and rejects conflicting or older builds. Do not publish automatically on compile.
- Never reuse a distributed device version/build for different binary bytes. Preserve the exact original artifact and previous binaries. Shared code changes advance SueloCore version; unrelated devices need not be deployed.
- Distinguish source committed, compiled, published and installed/field-tested. No release is implied by successful compilation. Record actual installed version and meaningful field evidence in the existing backlog.
- Keep native equipment protections, authenticated remote access, OTA image verification and device configuration. If OTA fails, retain running image and use USB recovery if necessary; never erase NVS or SD as routine update procedure.
