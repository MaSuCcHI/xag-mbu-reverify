OPENQASM 2.0;
include "qelib1.inc";
qreg q[6];
creg c[1];
ccx q[0], q[1], q[4];
ccx q[2], q[3], q[5];
cx q[5], q[4];
ccx q[2], q[3], q[5];
