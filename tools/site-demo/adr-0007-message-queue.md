# ADR-0007: Use a message queue for order events

| Field | Value |
|-------|-------|
| Status | Proposed, drafted by an AI tool |
| Deciders | Platform architecture group |

## Decision

Publish an `OrderPlaced` event to a **message queue**. Billing, stock and notifications each read from it, so checkout no longer waits for them.

```mermaid
flowchart LR
    A[Order service] --> B[Message queue]
    B --> C[Billing]
    B --> D[Stock]
    B --> E[Notifications]
```
