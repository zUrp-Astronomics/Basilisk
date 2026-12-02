# Sony E-mount interoperability

[Français](README.fr.md)

A body-side reference for projects that need to power, identify and drive an E-mount lens. It combines original captures, public prior work and explicitly labelled static analysis. It is an interface reference, not an implementation of a proprietary lens or a claim of universal compatibility.

## Read in this order

1. [Evidence and scope](provenance.md): what is observed, inferred or simulated, and what this edition omits.
2. [Common protocol](protocol.md): contacts, handshake, frames, message layouts, encodings and disagreements.
3. [Samyang](samyang.md): AF 135 behavior, model differences and the restricted Custom interface.
4. [Tamron](tamron.md): admission rules, phase changes, motion and limits of the static evidence.
5. [Capture guide](traces.md): original logs and their historical context. [Capture manifest](traces/manifest.json).

Offsets start after a message's type byte; lengths include that byte. Keep source and model/version scope with any fact reused elsewhere. Numerical section IDs in the brand references remain available for the firmware's comments.

## How to read it

The [manual](../MANUAL.md) covers building and use. Start here with the provenance: the real captures, the controller's code and the firmware analyses do not carry the same weight. The simulator adds no hardware proof.

The common protocol gives contacts, frames, sizes and fields; the two supplements explain the differences that matter to the controller. The interoperability conclusions are kept, the internal calibration and factory-programming details are left out. The eleven published captures stay intact to preserve their value as evidence.

## Licence

See the repository [licence and third-party notices](../../README.md#license). Attribution of earlier work remains in [Prior art](protocol.md#10-prior-art).
