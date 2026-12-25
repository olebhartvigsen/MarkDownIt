# Order event flow

```mermaid
sequenceDiagram
    participant Order as Order service
    participant Queue as Message queue
    participant Billing
    participant Stock
    Order->>Queue: publish OrderPlaced
    Queue->>Billing: deliver event
    Queue->>Stock: deliver event
    Billing-->>Queue: acknowledge
    Stock-->>Queue: acknowledge
```
