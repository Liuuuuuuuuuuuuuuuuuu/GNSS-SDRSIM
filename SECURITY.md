# Security policy

## Reporting a vulnerability

Do not open a public issue for a vulnerability that could enable unauthorized
RF transmission, command injection, privilege escalation, unsafe device access,
or exposure of captured Remote ID data.

Report it privately to:

```text
C111110117@nkust.edu.tw
```

Include the affected commit, component, reproduction conditions and impact.
Do not include private keys, access tokens, personal Remote ID captures or other
third-party secrets. Allow the maintainer reasonable time to investigate before
public disclosure.

## Supported code

Security fixes are developed against the repository's active development
branch. Older binaries and historical branches may not receive backports.
Always identify the exact commit SHA when reporting a problem.

## Operational safety

- Treat every RF transmit path as disabled until containment and authorization
  have been independently verified.
- Prefer conducted testing through suitable attenuation or an RF shielded
  enclosure.
- Do not grant the entire GUI root privileges. Grant only the minimum capability
  required by a hardware bridge.
- Do not commit `.env.local`, SSH keys, credentials, raw captures containing
  personal data, or runtime logs.
- Remote ID input is untrusted network/radio data even when received on
  localhost through a bridge.

This policy is not a statement that any release is certified for safety,
security, regulatory compliance or production use.
