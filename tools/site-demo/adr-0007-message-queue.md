# ADR-0007: Order queue

Status: **Proposed**, drafted by an AI tool. Review due Friday.

## Decision

Publish an `OrderPlaced` event to a **message queue**. Billing, stock and notifications each read from it, so checkout no longer waits for them.

```mermaid
flowchart LR
    A[Order service] --> B[Message queue]
    B --> C[Billing]
    B --> D[Stock]
    B --> E[Notifications]
```
