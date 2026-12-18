OPENQASM 2.0;
include "qelib1.inc";
qreg q[8];
creg c[1];
cx q[0], q[7];
cx q[2], q[7];
cx q[4], q[7];
cx q[5], q[7];
