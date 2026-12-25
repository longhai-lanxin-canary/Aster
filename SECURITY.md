# Security Policy

## Supported Versions

The project is at the 0.1.x foundation stage; security fixes are accepted on the `main` branch only.

## Reporting a Vulnerability

**Do not report security vulnerabilities through public issues.** Use GitHub's "Report a vulnerability"
(Private vulnerability reporting) feature, or contact the repository maintainers for a private channel.

Please include, where possible:

- Affected module and version
- Reproduction steps or a minimal test case
- Potential impact (crash, out-of-bounds write, fidelity break, offline-constraint violation, etc.)

## Offline Constraints as a Security Boundary

Aster's core promise is **full functionality without network access**. Any path that could be abused
to exfiltrate data is treated as a security defect, including:

- Linking network symbols at build time
- Triggering external resource fetches during document parsing (remote images, external stylesheets,
  font URLs, hyperlink prefetching)
- Telemetry, crash reporting, or automatic update checks

The CI `offline-audit` workflow is a required gate; any bypass blocks merge immediately.

## Response Time

Security reports are acknowledged within 7 business days, and fixes take priority over all feature work.
