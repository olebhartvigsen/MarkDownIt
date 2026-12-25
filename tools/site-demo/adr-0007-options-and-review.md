# ADR-0007: Options

## Options considered

| Option | Effort | Failure handling | Verdict |
|--------|--------|------------------|---------|
| Keep direct calls | None | Checkout waits on every step | Rejected |
| Message queue | Medium | Retries and a dead letter queue | **Chosen** |

## Review checklist

- [x] Context matches the current order flow
- [x] Diagram matches the text
- [ ] Retention period confirmed with security
- [ ] Rollout plan agreed with operations
