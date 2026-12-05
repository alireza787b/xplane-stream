# Contributing

For a bug, start with the [troubleshooting guide](docs/troubleshooting.md) and look for an existing [issue](https://github.com/alireza787b/xplane-stream/issues). Include the plugin version, operating system, capture source, receiver, and exact steps.

For a code change, build the plugin using the [developer instructions](docs/build.md). Run CTest and check the affected behavior in X-Plane when possible. Keep the pull request focused. Describe what changed, how you verified it, and which platform or simulator checks are still pending. For user-facing changes, update the relevant guide and include a screenshot if the controls changed.

The simulator plugin uses XPLM for its controls. Platform capture workers emit BGRA frames to FFmpeg. MediaMTX serves RTSP when a view uses that transport. Keep platform capture details out of the controller and simulator API calls on the simulator thread.

Use [private vulnerability reporting](https://github.com/alireza787b/xplane-stream/security/advisories/new) for a security issue.
