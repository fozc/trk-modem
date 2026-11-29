# Conformance Checklist

Walk every section for the protocol in scope. An item is a candidate until it has a specification clause and a traced code location.

## Framing

- Start/end delimiters, length field or silent-interval framing as specified.
- Behavior on a frame split across receive calls and on two frames in one buffer.
- Byte stuffing or escaping applied and removed symmetrically.
- Partial frame discarded after the specified gap or timeout, and the parser returns to idle.

## Field encoding

- Byte order of every multi-byte field (CS-9.12); bit order inside bytes.
- Signed values, scaling factors, units and reserved bits as specified.
- Length fields counted over exactly the bytes the specification says.
- Reserved fields sent with the specified value and ignored or rejected on receive as specified.

## Integrity check

- Algorithm parameters match (polynomial, initial value, reflection, final XOR).
- Check value byte order on the wire.
- Coverage: which bytes are included.
- The specification's test vector produces the expected value through the real function.
- Frames with a wrong check are handled as specified (usually silently discarded, no response).

## Addressing

- Own address, broadcast and reserved addresses.
- No response to broadcast when the specification forbids it.
- Frames for other addresses ignored without side effects.
- Address configuration limits and default address.

## Commands

- Every command of the claimed profile is implemented, with the specified request and response format.
- Unsupported commands answered with the specified error, not ignored or crashed on.
- Request limits enforced (number of registers/objects, maximum payload).
- Responses echo the fields the specification requires (function code, transaction or sequence number).

## Error handling

- Exception/negative response codes match the specification for each error condition.
- Errors that must be silent are silent; errors that must be answered are answered.
- A rejected request leaves device state unchanged.

## Timing

- Inter-character and inter-frame gaps, response timeouts and retry counts match the specification or the documented configuration.
- Timer units and tick conversion are correct; tick wraparound does not break timeouts.
- Turnaround delay before transmitting, and transmitter enable/disable timing on half-duplex buses.
- Session keep-alive, idle and reconnect timers.

## Session and state

- Connection setup and teardown sequence.
- Sequence numbers: start value, increment, wraparound, duplicate and out-of-order handling.
- Acknowledgment window and flow control.
- Behavior after a reset or restart of either side.

## Robustness

- Truncated, oversized, zero-length and concatenated frames.
- Random bytes and noise between frames.
- Maximum request rate; receive buffer full behavior.
- Recovery to a known state after any error without a device reset.
