# Safety and Feasibility Rules

## Safety classifications

Safety classification is separate from execution type. A test that is unsafe, impractical or insufficiently observable on a normal device gets execution type `HIL required`; its safety classification still describes the hazard.

- `Standard`: executable using normal controls and approved setup.
- `Controlled fault`: requires an approved fixture or controlled disconnection.
- `Safety review required`: may cause uncontrolled motion, excessive force/current/temperature, electrical risk, damage, corrupted persistent data, or defeated protection.

## Do not prescribe unsafe improvisation

Do not instruct testers to:

- short circuits or apply unspecified voltage/current;
- mechanically block an actuator without an approved method;
- bypass guards, protection, authentication, or safety interlocks;
- corrupt NVM or calibration without backup/recovery procedures;
- remove power during a hazardous operation without an approved rig;
- access exposed energized conductors;
- use body parts to trigger limits or obstruct motion.

## Equipment grounding

List equipment only when supported by the test method, such as:

- approved power supply;
- communication adapter/analyzer;
- sensor simulator;
- limit/fault injection fixture;
- measurement tool;
- load or motion fixture;
- device log capture tool.

If exact equipment or connection is unknown, state `Approved test fixture required` rather than inventing details.
