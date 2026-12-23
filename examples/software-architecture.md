# A reliable print queue

A print service accepts a document, renders it as a PDF and sends it to a printer. The user needs to know whether a retry could print a second copy.

## From request to receipt

```mermaid
flowchart LR
    A[Client] --> B[Job store]
    B --> C[Renderer]
    C --> D[Spooler]
    D --> E[Printer]
```

The client assigns each request a unique **job ID**. The service saves the job before acknowledging it. A retry with the same ID returns the stored state.

| State | Durable record | Next action |
| --- | --- | --- |
| Accepted | Source and job ID | Render PDF |
| Ready | PDF location | Submit to spooler |
| Submitted | Spooler receipt | Monitor progress |
| Complete | Completion time | Notify client |

## A status response

```json
{
  "job": "lab-042",
  "state": "submitted",
  "pages": 12,
  "receipt": "printer-3:981"
}
```

> [!WARNING]
> A timeout after submission leaves the outcome uncertain. Check the spooler for the job ID before sending the PDF again.

## Failure exercise

Stop the renderer after it writes the PDF but before it updates the job. Restart it and verify that only one job reaches the spooler. Repeat at the submission boundary and compare the evidence available for recovery.
