# Graphics Engine WebGPU

Implementation of WebGPU backend

## Timestamp and duration queries

Native and browser WebGPU use the standard `timestamp-query` feature. When a
timestamp or duration query object exists, each render and compute pass records
its start and end timestamps. Queries share these samples.

Create at least one timestamp or duration query before the first pass you
want to measure. If a pass starts without a time query object, any measurement
that needs that pass's start or end timestamp returns zero frequency.

- A timestamp query returns the end of the current pass or the most recently
  completed pass since the last flush. Before the first pass it returns the
  start of the next pass.
- A duration query measures from the start of the current or next pass to
  the end of the current or last completed pass. A query issued inside a
  pass includes the entire pass, including draws or dispatches after
  `EndQuery()`.

For a single-pass measurement, begin the query before the pass and end it
after the pass closes. Deferred clears count when their pass begins. If a
duration scope or a submission with a pending timestamp contains no timed
pass, the result has zero frequency. Short passes can have zero duration at
a valid frequency due to timer quantization.
