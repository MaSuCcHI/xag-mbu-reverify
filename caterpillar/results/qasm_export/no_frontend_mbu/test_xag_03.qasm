OPENQASM 2.0;
include "qelib1.inc";
qreg q[5];
creg c[1];
cx q[2], q[1];
ccx q[3], q[1], q[4];
cx q[2], q[1];
