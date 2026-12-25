# ADR-0007: Use a message queue for order events

| Field | Value |
|-------|-------|
| Status | Proposed, drafted by an AI tool |
| Deciders | Platform architecture group |
| Review due | Friday |

## Context

The order service calls billing, stock and notifications one after another. When billing is slow, checkout is slow. We want those steps to run on their own schedule and to survive a restart.

## Decision

Publish an `OrderPlaced` event to a **message queue**. Billing, stock and notifications each read from it independently.

```mermaid
flowchart LR
    A[Order service] --> B[(Message queue)]
    B --> C[Billing]
    B --> D[Stock]
    B --> E[Notifications]
```

### Event shape

```json
{
  "event": "OrderPlaced",
  "orderId": "A-10492",
  "currency": "EUR",
  "total": 129.90
}
```

## Options considered

| Option | Effort | Failure handling | Verdict |
|--------|--------|------------------|---------|
| Keep direct calls | None | Checkout waits on every step | Rejected |
| Message queue | Medium | Retries and a dead letter queue | **Chosen** |
| Full event streaming | High | Replay of every event | Later |

## Consequences

- Checkout no longer waits for billing or stock.
- Each consumer needs to handle the same event twice without harm.
- We need alerts on queue depth and on the dead letter queue.

## Review checklist

- [x] Context matches the current order flow
- [x] Diagram matches the text
- [ ] Retention period confirmed with security
- [ ] Rollout plan agreed with operations
