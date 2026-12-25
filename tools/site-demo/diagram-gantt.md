# Rollout plan

```mermaid
gantt
    title Order queue rollout
    dateFormat DD/MM/YYYY
    section Build
    Queue and publisher :build, 05/01/2027, 8d
    Billing consumer :bill, after build, 6d
    Stock consumer :stock, after build, 6d
    section Release
    Load test :test, after bill, 4d
    Switch over :live, after test, 2d
```
