# ONVIF Video Access

ONVIF discovers cameras, reads video Profiles and resolves RTSP addresses. Video uses the existing pull, decode, preview, snapshot and scene-task pipeline. PTZ, audio, event subscriptions and recording search are outside this implementation. This is not an ONVIF certification claim.

## Connect a camera

1. Enable ONVIF on the camera and create a user with video access. Some cameras maintain separate ONVIF and web-management accounts.
2. Add an ONVIF source under Video Input and choose the Manual setup or Auto discovery tab. Separate RTSP credentials are unchecked by default; checking the option reveals their fields.
3. Manual setup: enter a channel name, camera IP address and ONVIF credentials, then click Add channel. The platform queries a stream and saves automatically. Query failures display an error without creating a channel. Ports and complete Device Service paths are also accepted.
4. Auto discovery: before discovery, only the search controls are shown, with no credential fields. The edge device searches all available interfaces and retrieves addresses and channel names. The list shows channel name, read-only IP address, ONVIF username and masked password. Each device has independent credentials prefilled with `admin / admin`; these are input defaults, not discovered credentials. Check and edit each account, select devices and click Add selected devices. Expand a row to enable optional separate RTSP credentials. Neither discovery nor typing sends authentication requests; adding automatically retrieves a stream and saves the channel. Discovery runs on the edge device, not the browser. Use manual entry across routed networks where multicast is unavailable.
5. Use the video list to preview, capture snapshots and assign scene tasks. “Device reachable, stream unverified” means the ONVIF service port accepted a connection and the channel has no video dimensions yet. After the first streaming attempt the list shows video information or the cause of failure.

New channels automatically select a Profile with valid dimensions and H264/H265/MJPEG encoding: highest resolution first, then highest frame rate, preferring H264 when both are equal. Names are not used to infer main/sub streams, and camera encoding settings are not changed. Editing prefers the existing Profile. The simplified UI does not expose Profile selection; the underlying API still accepts explicit Profiles.

Some cameras omit encoder configuration from their video Profiles in H265 mode. Profiles with a video source are retained: the platform first queries an explicitly linked encoder configuration, then briefly probes the RTSP stream with the existing media module if metadata is still incomplete. This reads actual codec, dimensions and frame rate using the ONVIF credentials or configured separate RTSP credentials, without creating a preview, analysis task or changing camera settings. Complete Profiles do not trigger RTSP probing. Each request supplements at most four incomplete Profiles, with at most five seconds per RTSP probe and a shared twenty-second budget for all queries. Existing codec and resolution validation still applies.

Duplicate endpoint/Profile pairs are rejected. Stream and result columns are omitted; failures appear below the corresponding channel name without blocking other devices. Correct that row's credentials and add again to retry. Repeated discovery preserves edited names and credentials. Successfully saved rows are skipped. Row passwords are cleared from memory after successful addition or dialog closure and are not persisted in the browser. Cancel stops pending work but does not abort an in-flight request; dispatched saves retain their success results.

## Maintenance

- Editing changes a channel's name, endpoint or credentials. Empty password fields preserve existing secrets. Saving automatically queries the stream again and causes active video to resolve its address again.
- Authentication failures may indicate a separate ONVIF user, insufficient permissions or clock skew. The client compensates its request timestamp without changing the camera clock.
- If Profile discovery succeeds but video fails, check RTSP permissions, credentials, ports and codec support. SOAP authentication does not prove RTSP authentication.
- If a snapshot or the channel list shows an RTSP 5xx error, check the camera's stream settings and concurrent connection limit. Test the main and secondary streams using RTSP over TCP from the same network with the same credentials. A 5xx response alone does not identify the underlying cause.
- If the stream fails to open, edit the channel and select “Test and switch to another stream from the same video source” before saving. This option requires a known video source identifier and an unchanged endpoint. The system skips the saved Profile, probes up to four alternatives on that source and applies the usual ranking to streams with readable video metadata. If none qualify, the configuration stays unchanged. Check the image, resolution and task regions after switching.
- During addition, an RTSP URL retrieval error points to the ONVIF service; a video metadata probe error points to RTSP or the actual stream; an RTSP authentication error requires checking video permissions and separate RTSP credentials. Discovery alone does not validate credentials.
- For missing discoveries, check edge-device interfaces, UDP 3702 and multicast routing, or use manual entry.
- Requests have bounded timeouts, concurrency limits and retry backoff. Existing scene assignments remain reusable after recovery or credential changes.
- Compare latency using the same Profile, codec, frame rate, GOP and player. ONVIF ultimately uses RTSP and adds no video transcoding pipeline.

Camera configuration stores a logical `onvif://` identifier instead of a password-bearing RTSP URL. Encrypted credentials and their key reside together under the runtime configuration's `onvif/` directory; back up the entire directory. Missing keys must be restored rather than overwriting existing configuration. Encryption does not replace access control; use a trusted network or HTTPS for platform administration.

## Boundaries

Implemented: per-interface IPv4 discovery, manual endpoints, SOAP UsernameToken PasswordDigest and HTTP Digest, Media2 with Media1 fallback. HTTPS certificates are verified; self-signed certificates are not automatically trusted. Advertised SOAP services must remain on the original host. Vendor interoperability requires real-device testing.

Discovery connects to the reply sender's actual IPv4 address while preserving the scheme, port and path of valid advertised service URIs. This handles incorrect hostnames and IPv6-only advertisements without sending credentials to an unrelated advertised host. If no valid URI exists, the default `/onvif/device_service` path is tried; query failures are shown and manual entry remains available. HTTPS certificate verification stays enabled.

Existing video and task APIs remain in use. New authenticated routes are `/gtw/cwai/Camera/OnvifInterfaces`, `OnvifDiscover`, `OnvifProbe`, `OnvifGet` and `OnvifSave`. Clients must check `resData.success` and machine-readable `resData.error`. Do not log credential-bearing request bodies.
