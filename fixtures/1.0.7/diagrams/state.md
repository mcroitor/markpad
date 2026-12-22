```mermaid
stateDiagram-v2
    [*] --> Ready
    Ready --> Done : Run
    Done --> [*]
```
