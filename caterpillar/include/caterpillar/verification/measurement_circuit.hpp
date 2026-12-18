/*------------------------------------------------------------------------------
| Measurement-based quantum circuit representation, OpenQASM 2.0 exporter,
| and exact state-vector verifier for 0T measurement-based uncomputation.
*-----------------------------------------------------------------------------*/
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <kitty/dynamic_truth_table.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <mockturtle/networks/xag.hpp>

namespace caterpillar
{

struct measurement_gate
{
  enum class kind_t
  {
    pauli_x,
    cx,
    mcx,
    measure_uncompute
  };

  kind_t kind;
  uint32_t target{0};
  /* For cx / mcx: (qubit_index, is_complemented) */
  std::vector<std::pair<uint32_t, bool>> controls;
  /* For measure_uncompute: Z qubits and CZ qubit pairs applied when outcome is |1> */
  std::vector<uint32_t> z_qubits;
  std::vector<std::pair<uint32_t, uint32_t>> cz_qubits;
  std::vector<std::array<uint32_t, 3>> ccz_qubits;
};

struct measurement_circuit
{
  uint32_t num_qubits{0};
  std::vector<uint32_t> input_qubits;
  std::vector<uint32_t> output_qubits;
  std::vector<measurement_gate> gates;

  void add_x( uint32_t t )
  {
    gates.push_back( measurement_gate{measurement_gate::kind_t::pauli_x, t, {}, {}, {}, {}} );
  }

  void add_cx( uint32_t c, uint32_t t )
  {
    gates.push_back( measurement_gate{measurement_gate::kind_t::cx, t, {{c, false}}, {}, {}, {}} );
  }

  void add_mcx( std::vector<std::pair<uint32_t, bool>> const& ctrls, uint32_t t )
  {
    gates.push_back( measurement_gate{measurement_gate::kind_t::mcx, t, ctrls, {}, {}, {}} );
  }

  void add_measure_uncompute( uint32_t t,
                              std::vector<uint32_t> const& z_qs,
                              std::vector<std::pair<uint32_t, uint32_t>> const& cz_qs,
                              std::vector<std::array<uint32_t, 3>> const& ccz_qs = {} )
  {
    gates.push_back( measurement_gate{measurement_gate::kind_t::measure_uncompute, t, {}, z_qs, cz_qs, ccz_qs} );
  }
};

/*! \brief Export a measurement_circuit to OpenQASM 2.0 with classical feedback. */
inline void write_qasm_with_measurements( measurement_circuit const& mc, std::ostream& os = std::cout )
{
  os << "OPENQASM 2.0;\n";
  os << "include \"qelib1.inc\";\n";
  os << "qreg q[" << mc.num_qubits << "];\n";
  os << "creg c[1];\n";

  for ( auto const& g : mc.gates )
  {
    switch ( g.kind )
    {
    case measurement_gate::kind_t::pauli_x:
      os << "x q[" << g.target << "];\n";
      break;
    case measurement_gate::kind_t::cx:
      os << "cx q[" << g.controls[0].first << "], q[" << g.target << "];\n";
      break;
    case measurement_gate::kind_t::mcx:
      for ( auto const& [cq, pol] : g.controls )
      {
        if ( pol )
          os << "x q[" << cq << "];\n";
      }
      if ( g.controls.size() == 2 )
      {
        os << "ccx q[" << g.controls[0].first << "], q[" << g.controls[1].first << "], q[" << g.target << "];\n";
      }
      else if ( g.controls.size() == 1 )
      {
        os << "cx q[" << g.controls[0].first << "], q[" << g.target << "];\n";
      }
      else if ( g.controls.empty() )
      {
        os << "x q[" << g.target << "];\n";
      }
      for ( auto const& [cq, pol] : g.controls )
      {
        if ( pol )
          os << "x q[" << cq << "];\n";
      }
      break;
    case measurement_gate::kind_t::measure_uncompute:
      os << "h q[" << g.target << "];\n";
      os << "measure q[" << g.target << "] -> c[0];\n";
      os << "if (c==1) x q[" << g.target << "];\n";
      for ( auto zq : g.z_qubits )
      {
        os << "if (c==1) z q[" << zq << "];\n";
      }
      for ( auto const& [q1, q2] : g.cz_qubits )
      {
        os << "if (c==1) cz q[" << q1 << "], q[" << q2 << "];\n";
      }
      for ( auto const& q3 : g.ccz_qubits )
      {
        os << "if (c==1) h q[" << q3[2] << "];\n";
        os << "if (c==1) ccx q[" << q3[0] << "], q[" << q3[1] << "], q[" << q3[2] << "];\n";
        os << "if (c==1) h q[" << q3[2] << "];\n";
      }
      break;
    }
  }
}

/*! \brief Exact state-vector verification of a measurement-based quantum circuit against an XAG.
 *
 * Simulates the full superposition state H^{\otimes n} |0...0> through all gates.
 * At every measurement_uncompute gate, verifies that BOTH the |0> measurement branch
 * and the phase-corrected |1> measurement branch are identical up to a global sign (+/-1)
 * and leave the target ancilla strictly in |0>.
 * At the end of the circuit, verifies that:
 *  - Every input basis state |x> maps to |x> on input qubits, |f(x)> on output qubits,
 *    and |0> on all non-input, non-output (ancilla) qubits.
 *  - All relative phases are preserved (no phase kickback / entanglement left behind).
 *
 * Note: requires 2^{mc.num_qubits} doubles (~8 * 2^Q bytes), so practical for Q <= 22.
 */
inline bool verify_measurement_circuit( measurement_circuit const& mc,
                                        mockturtle::xag_network const& xag,
                                        std::string* error_msg = nullptr )
{
  const uint32_t Q = mc.num_qubits;
  const uint32_t n_pis = xag.num_pis();
  const uint32_t n_pos = xag.num_pos();

  if ( Q > 22 )
  {
    if ( error_msg )
      *error_msg = "Too many qubits for exact state-vector simulation (Q=" + std::to_string( Q ) + " > 22)";
    return false;
  }

  if ( mc.input_qubits.size() != n_pis || mc.output_qubits.size() != n_pos )
  {
    if ( error_msg )
      *error_msg = "Input/output qubit count mismatch";
    return false;
  }

  const uint64_t dim = 1ULL << Q;
  /* Real amplitudes suffice because X, CX, MCX, H, Z, CZ are all real matrices. */
  std::vector<double> state( dim, 0.0 );

  const double init_amp = 1.0 / std::sqrt( static_cast<double>( 1ULL << n_pis ) );
  for ( uint64_t x = 0; x < ( 1ULL << n_pis ); ++x )
  {
    uint64_t idx = 0;
    for ( uint32_t i = 0; i < n_pis; ++i )
    {
      if ( ( x >> i ) & 1ULL )
        idx |= ( 1ULL << mc.input_qubits[i] );
    }
    state[idx] = init_amp;
  }

  const double eps = 1e-9;

  for ( size_t gidx = 0; gidx < mc.gates.size(); ++gidx )
  {
    auto const& g = mc.gates[gidx];
    const uint64_t tbit = 1ULL << g.target;

    if ( g.kind == measurement_gate::kind_t::pauli_x )
    {
      for ( uint64_t i = 0; i < dim; ++i )
      {
        if ( ( i & tbit ) == 0 )
        {
          std::swap( state[i], state[i | tbit] );
        }
      }
    }
    else if ( g.kind == measurement_gate::kind_t::cx )
    {
      const uint64_t cbit = 1ULL << g.controls[0].first;
      for ( uint64_t i = 0; i < dim; ++i )
      {
        if ( ( i & cbit ) && ( ( i & tbit ) == 0 ) )
        {
          std::swap( state[i], state[i | tbit] );
        }
      }
    }
    else if ( g.kind == measurement_gate::kind_t::mcx )
    {
      uint64_t mask = 0;
      uint64_t expected = 0;
      for ( auto const& [cq, pol] : g.controls )
      {
        mask |= ( 1ULL << cq );
        if ( !pol )
          expected |= ( 1ULL << cq );
      }
      for ( uint64_t i = 0; i < dim; ++i )
      {
        if ( ( ( i & mask ) == expected ) && ( ( i & tbit ) == 0 ) )
        {
          std::swap( state[i], state[i | tbit] );
        }
      }
    }
    else if ( g.kind == measurement_gate::kind_t::measure_uncompute )
    {
      const double inv_sqrt2 = 1.0 / std::sqrt( 2.0 );

      /* Apply H on target qubit:
       * branch0[i] = (state[i] + state[i|tbit]) / sqrt(2)   (outcome |0>)
       * branch1[i] = (state[i] - state[i|tbit]) / sqrt(2)   (outcome |1>, after X(t) reset)
       */
      double norm0 = 0.0;
      double norm1 = 0.0;
      double global_sign = 0.0;

      for ( uint64_t i = 0; i < dim; ++i )
      {
        if ( i & tbit )
          continue;

        const double a0 = state[i];
        const double a1 = state[i | tbit];
        const double b0 = ( a0 + a1 ) * inv_sqrt2;
        double b1 = ( a0 - a1 ) * inv_sqrt2;

        /* Apply Z and CZ phase correction to branch1 */
        int phase_parity = 0;
        for ( auto zq : g.z_qubits )
        {
          if ( ( i >> zq ) & 1ULL )
            phase_parity ^= 1;
        }
        for ( auto const& [q1, q2] : g.cz_qubits )
        {
          if ( ( ( i >> q1 ) & 1ULL ) && ( ( i >> q2 ) & 1ULL ) )
            phase_parity ^= 1;
        }
        for ( auto const& q3 : g.ccz_qubits )
        {
          if ( ( ( i >> q3[0] ) & 1ULL ) && ( ( i >> q3[1] ) & 1ULL ) && ( ( i >> q3[2] ) & 1ULL ) )
            phase_parity ^= 1;
        }
        if ( phase_parity )
          b1 = -b1;

        norm0 += b0 * b0;
        norm1 += b1 * b1;

        /* Check that branch0 and corrected branch1 agree up to a single global sign */
        if ( std::abs( b0 ) > eps || std::abs( b1 ) > eps )
        {
          if ( std::abs( std::abs( b0 ) - std::abs( b1 ) ) > 1e-7 )
          {
            if ( error_msg )
            {
              std::ostringstream oss;
              oss << "Measurement uncompute amplitude mismatch at gate #" << gidx
                  << " target q" << g.target << " basis " << i
                  << ": b0=" << b0 << " b1_corr=" << b1;
              *error_msg = oss.str();
            }
            return false;
          }
          if ( std::abs( b0 ) > eps )
          {
            double s = ( b0 * b1 >= 0.0 ) ? 1.0 : -1.0;
            if ( global_sign == 0.0 )
            {
              global_sign = s;
            }
            else if ( s != global_sign )
            {
              if ( error_msg )
              {
                std::ostringstream oss;
                oss << "Measurement uncompute relative phase error at gate #" << gidx
                    << " target q" << g.target << " basis " << i
                    << ": b0=" << b0 << " b1_corr=" << b1;
                *error_msg = oss.str();
              }
              return false;
            }
          }
        }

        /* Project onto |0> branch (renormalized below) */
        state[i] = b0;
        state[i | tbit] = 0.0;
      }

      if ( std::abs( norm0 - 0.5 ) > 1e-6 || std::abs( norm1 - 0.5 ) > 1e-6 )
      {
        if ( error_msg )
        {
          std::ostringstream oss;
          oss << "Unexpected measurement probabilities at gate #" << gidx
              << " target q" << g.target << ": p0=" << norm0 << " p1=" << norm1;
          *error_msg = oss.str();
        }
        return false;
      }

      const double scale = 1.0 / std::sqrt( norm0 );
      for ( uint64_t i = 0; i < dim; ++i )
      {
        state[i] *= scale;
      }
    }
  }

  /* Compare final state against XAG truth tables */
  auto tt_xag = mockturtle::simulate<kitty::dynamic_truth_table>( xag, {n_pis} );

  std::vector<double> expected_state( dim, 0.0 );
  for ( uint64_t x = 0; x < ( 1ULL << n_pis ); ++x )
  {
    uint64_t idx = 0;
    for ( uint32_t i = 0; i < n_pis; ++i )
    {
      if ( ( x >> i ) & 1ULL )
        idx |= ( 1ULL << mc.input_qubits[i] );
    }
    for ( uint32_t o = 0; o < n_pos; ++o )
    {
      if ( kitty::get_bit( tt_xag[o], x ) )
        idx |= ( 1ULL << mc.output_qubits[o] );
    }
    expected_state[idx] = init_amp;
  }

  double global_sign = 0.0;
  for ( uint64_t i = 0; i < dim; ++i )
  {
    if ( std::abs( state[i] ) > 1e-7 || std::abs( expected_state[i] ) > 1e-7 )
    {
      if ( std::abs( std::abs( state[i] ) - std::abs( expected_state[i] ) ) > 1e-6 )
      {
        if ( error_msg )
        {
          std::ostringstream oss;
          oss << "Final state mismatch at basis " << i
              << ": got=" << state[i] << " expected=" << expected_state[i];
          *error_msg = oss.str();
        }
        return false;
      }
      if ( std::abs( expected_state[i] ) > 1e-7 )
      {
        double s = ( state[i] * expected_state[i] >= 0.0 ) ? 1.0 : -1.0;
        if ( global_sign == 0.0 )
          global_sign = s;
        else if ( s != global_sign )
        {
          if ( error_msg )
          {
            std::ostringstream oss;
            oss << "Final state relative phase error at basis " << i
                << ": got=" << state[i] << " expected=" << expected_state[i];
            *error_msg = oss.str();
          }
          return false;
        }
      }
    }
  }

  return true;
}

} // namespace caterpillar
